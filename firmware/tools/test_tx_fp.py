#!/usr/bin/env python3
"""The library's transmitters run only in tasks with a VFP context, as a
test.

    python3 tools/test_tx_fp.py [SRC]

shackbox-modes is built hard-float (VFP and NEON; docs/INTEGRATION.md):
its code may use the floating-point registers anywhere, even for a copy.
A FreeRTOS task that has not said portTASK_USES_FLOATING_POINT() has no
VFP context saved on a switch, so library code there can corrupt the
registers of a task that has one (the voc task's modulators, the
decoders), or be corrupted by them. Reads the sources (SRC, default src/
next to this folder); builds and runs nothing. Checks:

  - gen_tx_poll() (the shared transmit path's one poll: AUDIO's start
    and samples, every mode's stop) is called only from main.c's
    dsp_task, and dsp_task says portTASK_USES_FLOATING_POINT() before
    it; the voc task (FREQ's start, samples and stop) says it too;
  - in app/gen_tx.c a mode's callbacks (->start, ->stop, ->freq,
    ->audio, ->picture ...) are called only from functions that only
    gen_tx_poll or the voc task's dv_mode reach, never from what the gui
    task calls (gen_tx_start, gen_tx_arm, gen_tx_stop ...);
  - in every file with a struct gen_tx_mode, each function that calls
    the library (sbx_*) is one of that mode's callbacks, or only reached
    from them, or one of the few named below that a VFP task runs (each
    checked: its callers are in that task's file and reached from its
    task function, which says portTASK_USES_FLOATING_POINT()), and a
    callback is never called by name from anything else;
  - the packet link (app/pkt_link.c, on gen_tx as the BBS): its poll and
    fast run only through aprs_rx's hook (bbs.c on_poll, on_fast), which
    only aprs_rx.c's aprs_task calls (it says
    portTASK_USES_FLOATING_POINT()); ARDOP's (app/ardop_tx.c) poll only
    from ardop.c's ardop_task (VFP);
  - Olivia's receiver (app/olivia_rx.c, the OLIVIA page's, which sends
    with olivia_tx.c on gen_tx): every function there that calls the
    library is called only from its app's olivia_task
    (apps/olivia/olivia_run.c, which says portTASK_USES_FLOATING_POINT()),
    or is the 12 kHz conversion's callback, which olivia_task registers
    and olivia_rx_step feeds and nothing calls by name.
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


_texts = {}
_funcs = {}


def read(rel):
    if rel not in _texts:
        with open(os.path.join(SRC, rel), encoding="utf-8", errors="replace") as f:
            _texts[rel] = f.read()
    return _texts[rel]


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


def functions(src):
    """name -> body (between its braces), for the file's function definitions"""
    if src in _funcs:
        return _funcs[src]
    s = strip(src)
    out = {}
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
        out[name] = s[m.end():i - 1]
    _funcs[src] = out
    return out


def calls(body, names):
    return {n for n in names if re.search(r"\b" + re.escape(n) + r"\s*\(", body)}


def callers(funcs, name):
    return {f for f, b in funcs.items() if f != name and re.search(r"\b" + re.escape(name) + r"\s*\(", b)}


def reach(funcs, roots):
    """the file's functions reached from @roots by direct calls"""
    seen, todo = set(), list(roots)
    while todo:
        f = todo.pop()
        if f in seen or f not in funcs:
            continue
        seen.add(f)
        todo.extend(calls(funcs[f], funcs.keys()))
    return seen


def fp_closure(funcs, entries, static_names):
    """@entries, and every static function all of whose callers in the
    file are in the set (and that has one), to a fixed point"""
    fp = set(entries)
    changed = True
    while changed:
        changed = False
        for f in funcs:
            if f in fp or f not in static_names:
                continue
            cs = callers(funcs, f)
            if cs and cs <= fp:
                fp.add(f)
                changed = True
    return fp


def statics(src):
    return set(re.findall(r"^static\b[^;{(]*?\b([A-Za-z_]\w*)\s*\(", strip(src), re.M))


def fp_task(rel, task):
    """@task in @rel says portTASK_USES_FLOATING_POINT() before anything else it calls"""
    f = functions(read(rel)).get(task)
    if f is None:
        return False
    first_call = re.search(r"\b([A-Za-z_]\w*)\s*\(", f)
    return first_call is not None and first_call.group(1) == "portTASK_USES_FLOATING_POINT"


def all_sources():
    for d, ds, fs in os.walk(SRC):
        ds.sort()                       # the same order on every computer (#156)
        rel_d = os.path.relpath(d, SRC)
        if rel_d.split(os.sep)[0] in ("tests", "sim"):
            continue
        for f in sorted(fs):
            if f.endswith(".c"):
                yield os.path.join(rel_d, f) if rel_d != "." else f


# ---------------------------------------------------------------- the tasks

ok(fp_task("app/main.c", "dsp_task"),
   "main.c dsp_task (runs gen_tx_poll): portTASK_USES_FLOATING_POINT() first")
ok(fp_task("app/voc_cmd.c", "voc_task"), "voc_cmd.c voc_task: portTASK_USES_FLOATING_POINT() first")
poll_callers = []
for rel in all_sources():
    if rel.replace(os.sep, "/") == "app/gen_tx.c":
        continue
    if "gen_tx_poll" not in read(rel):
        continue
    for f, b in functions(read(rel)).items():
        if re.search(r"\bgen_tx_poll\s*\(", b):
            poll_callers.append(rel.replace(os.sep, "/") + ":" + f)
ok(fp_task("apps/kit/app_kit.c", "dsp_task"),
   "apps/kit/app_kit.c dsp_task (an app's gen_tx_poll): portTASK_USES_FLOATING_POINT() first")
ok(poll_callers in (["app/main.c:dsp_task"], ["app/main.c:dsp_task", "apps/kit/app_kit.c:dsp_task"]),
   "gen_tx_poll called only from main.c dsp_task (and an app's, app_kit.c dsp_task): %s" % poll_callers)
ok("gen_tx_voc_mode" in functions(read("app/voc_cmd.c")).get("voc_mode_now", "") or
   re.search(r"\bgen_tx_voc_mode\s*\(", strip(read("app/voc_cmd.c"))) is not None,
   "voc_cmd.c runs gen_tx's FREQ mode (gen_tx_voc_mode)")

# ---------------------------------------------------------------- gen_tx.c

gsrc = read("app/gen_tx.c")
gf = functions(gsrc)
gstat = statics(gsrc)
g_entries = {"gen_tx_poll", "voc_tx_start", "voc_tx_sample", "voc_tx_stop"}
ok(g_entries <= set(gf), "gen_tx.c has gen_tx_poll and the voc task's voc_tx_*")
g_fp = fp_closure(gf, g_entries, gstat)
for f, b in sorted(gf.items()):
    if re.search(r"->\s*(start|stop|freq|audio|picture|prep)\s*\(", b):
        ok(f in g_fp, "gen_tx.c %s calls a mode's callback but is not reached only from gen_tx_poll or the voc task" % f)
for f in ("gen_tx_start", "gen_tx_arm", "gen_tx_stop", "gen_tx_disarm", "gen_tx_unlock", "gen_tx_cmd"):
    ok(f in gf and not (reach(gf, [f]) & {x for x, b in gf.items()
                                            if re.search(r"->\s*(start|stop|freq|audio|picture|prep)\s*\(", b)}),
       "gen_tx.c %s (the gui task, the console) reaches no mode callback" % f)
ok(re.search(r"\bsbx_\w+\s*\(", strip(gsrc)) is None, "gen_tx.c calls no library function itself")

# ---------------------------------------------------------------- the modes

# functions a VFP task runs, outside the mode's callbacks: file -> {name:
# (the task's file, the task's function)}
ALLOWED = {
    "app/ft8_tx.c": {
        "ft8_tx_work": ("app/ft8_rx.c", "ft8_task"),
        "ft8_tx_heard": ("app/ft8_rx.c", "ft8_task"),
        "ft8_tx_heard_done": ("app/ft8_rx.c", "ft8_task"),
    },
    # ARDOP's session runs in its own task (ardop.c ardop_task, VFP)
    "app/ardop_tx.c": {
        "ardop_tx_poll": ("app/ardop.c", "ardop_task"),
        "ardop_tx_session": ("app/ardop.c", "ardop_task"),
        "ardop_tx_data_pending": ("app/ardop.c", "ardop_task"),
        "ardop_tx_waiting": ("app/ardop.c", "ardop_task"),
    },
    # XARA.BIN's modem runs in its own task (apps/xara/xara.c xara_task, VFP)
    "apps/xara/xara_tx.c": {
        "xara_tx_poll": ("apps/xara/xara.c", "xara_task"),
        "xara_tx_audio": ("apps/xara/xara.c", "xara_task"),
    },
    # SmartBeacon's movement decision (#13, f32) runs in aprs_rx.c's
    # aprs_task (VFP), which calls aprs_smart_vfp(); the gui task reads only
    # the plain-int flag it sets
    "app/aprs_tx.c": {
        "aprs_smart_vfp": ("app/aprs_rx.c", "aprs_task"),
    },
    # the APRS digipeater (#13): its library work and keying run in the
    # aprs_task (VFP) through aprs_digi_vfp(); the gui task only arms/sets it
    "app/aprs_digi.c": {
        "aprs_digi_vfp": ("app/aprs_rx.c", "aprs_task"),
    },
    # a JS8 message made once before anything is keyed for it, in JS8.BIN's
    # own task (VFP); the gui task reads only the answer
    "app/js8_tx.c": {
        "js8_tx_check": ("apps/js8/js8_app.c", "js8_task"),
    },
    # a JT9 message the same way, in JT9.BIN's decoder task (VFP)
    "apps/weak/jt9_tx.c": {
        "jt9_tx_check": ("apps/weak/weak_app.c", "weak_task"),
    },
}

# functions run through aprs_rx's hook (app/aprs_rx.h struct aprs_rx_hook:
# its poll and fast, called only by aprs_rx.c's aprs_task, which says
# portTASK_USES_FLOATING_POINT()): file -> {name: (the hook's file, the
# hook function that alone calls it, the hook's member)}
HOOKED = {
    "app/pkt_link.c": {
        "pkt_link_poll": ("app/bbs.c", "on_poll", "poll"),
        "pkt_link_fast": ("app/bbs.c", "on_fast", "fast"),
    },
}


def hook_ok(rel, name, hrel, hfn, member):
    """@name (in @rel) is called only from @hfn in @hrel, which is only
    aprs_rx's hook @member, which only aprs_task calls"""
    hs = strip(read(hrel))
    hf = functions(read(hrel))
    good = hfn in hf and re.search(r"\bstatic\s+void\s+" + re.escape(hfn) + r"\s*\(", hs) is not None
    good = good and re.search(r"struct\s+aprs_rx_hook\s+\w+\s*=\s*\{[^}]*\b" + re.escape(hfn) + r"\b", hs) is not None
    good = good and not callers(hf, hfn)            # never called by name: the hook alone
    ar = functions(read("app/aprs_rx.c"))
    good = good and fp_task("app/aprs_rx.c", "aprs_task")
    good = good and re.search(r"\bhook->" + member + r"\s*\(", ar.get("aprs_task", "")) is not None
    good = good and all(not re.search(r"\bhook->" + member + r"\s*\(", b) for f, b in ar.items() if f != "aprs_task")
    where = []
    for orel in all_sources():
        orel = orel.replace(os.sep, "/")
        if orel == rel or name not in read(orel):
            continue
        for f, b in functions(read(orel)).items():
            if re.search(r"\b" + re.escape(name) + r"\s*\(", b):
                where.append(orel + ":" + f)
    return good and where == [hrel + ":" + hfn], where

modes = []
for rel in sorted(all_sources()):
    rel = rel.replace(os.sep, "/")
    s = read(rel)
    if rel == "app/gen_tx.c" or not re.search(r"\bstruct\s+gen_tx_mode\s+\w+\s*=", strip(s)):
        continue
    modes.append(rel)
    funcs = functions(s)
    stat = statics(s)
    cbs = set()
    for init in re.findall(r"struct\s+gen_tx_mode\s+\w+\s*=\s*\{(.*?)\};", strip(s), re.S):
        cbs |= set(re.findall(r"\.(?:start|stop|freq|audio|picture|prep)\s*=\s*([A-Za-z_]\w*)", init))
    allowed = ALLOWED.get(rel, {})
    for name, (trel, task) in allowed.items():
        ok(name in funcs, "%s: %s exists" % (rel, name))
        ok(fp_task(trel, task), "%s %s: portTASK_USES_FLOATING_POINT() first" % (trel, task))
        tf = functions(read(trel))
        from_task = reach(tf, [task])
        outside = []
        for orel in all_sources():
            orel = orel.replace(os.sep, "/")
            if orel == rel or name not in read(orel):
                continue
            for f, b in functions(read(orel)).items():
                if re.search(r"\b" + re.escape(name) + r"\s*\(", b):
                    if orel != trel or f not in from_task:
                        outside.append(orel + ":" + f)
        ok(not outside, "%s %s: called only from %s's %s: %s" % (rel, name, trel, task, outside))
    hooked = HOOKED.get(rel, {})
    for name, (hrel, hfn, member) in hooked.items():
        good, where = hook_ok(rel, name, hrel, hfn, member)
        ok(name in funcs and good, "%s %s: called only from %s's %s, aprs_rx's hook->%s (aprs_task, VFP): %s"
           % (rel, name, hrel, hfn, member, where))
    n_lib = len(re.findall(r"\bsbx_\w+\s*\(", strip(s)))
    ok(n_lib == sum(len(re.findall(r"\bsbx_\w+\s*\(", b)) for b in funcs.values()),
       "%s: every library call is inside a function this test reads" % rel)
    fp = fp_closure(funcs, (cbs & set(funcs)) | set(allowed) | set(hooked), stat)
    for f, b in sorted(funcs.items()):
        lib = sorted(set(re.findall(r"\b(sbx_\w+)\s*\(", b)))
        if lib:
            ok(f in fp, "%s %s calls the library (%s) outside the VFP tasks (a gen_tx callback, or one only they reach)"
               % (rel, f, ", ".join(lib)))
    for cb in sorted(cbs & set(funcs)):
        bad = sorted(callers(funcs, cb) - fp)
        ok(not bad, "%s: the callback %s is called by name from %s" % (rel, cb, bad))

ok(len(modes) >= 6, "the modes on gen_tx found: %s" % modes)
ok("app/olivia_tx.c" in modes and "app/ft8_tx.c" in modes, "Olivia's and FT8/FT4/JT65's senders checked: %s" % modes)

# ------------------------------------------------- Olivia's receiver

orx = "app/olivia_rx.c"
if os.path.exists(os.path.join(SRC, orx)):
    of = functions(read(orx))
    lib_fns = sorted(f for f, b in of.items() if re.search(r"\bsbx_\w+\s*\(", b))
    ok(len(re.findall(r"\bsbx_\w+\s*\(", strip(read(orx))))
       == sum(len(re.findall(r"\bsbx_\w+\s*\(", b)) for b in of.values()),
       "%s: every library call is inside a function this test reads" % orx)
    ok(set(lib_fns) == {"olivia_rx_push", "olivia_rx_step", "olivia_rx_let_go", "take_text"},
       "%s: the library called only in olivia_rx_step / _push / _let_go (and take_text): %s" % (orx, lib_fns))
    ok(set(callers(of, "take_text")) <= {"olivia_rx_step"}, "%s take_text: only from olivia_rx_step" % orx)
    ft = "app/ft8_rx.c"
    ok(fp_task(ft, "ft8_task"), "%s ft8_task: portTASK_USES_FLOATING_POINT() first" % ft)
    ok(re.search(r"\bsbx_audio_add\s*\(\s*12000\s*,\s*push12k\s*\)", functions(read(ft)).get("ft8_task", "")) is not None,
       "ft8_task registers push12k")
    fr = "apps/olivia/olivia_run.c"
    ff = functions(read(fr))
    ok(fp_task(fr, "olivia_task"), "%s olivia_task: portTASK_USES_FLOATING_POINT() first" % fr)
    ok(re.search(r"\bsbx_audio_add\s*\(\s*12000\s*,\s*olivia_rx_push\s*\)", ff.get("olivia_task", "")) is not None
       and re.search(r"\bsbx_audio_feed\s*\(", read(orx)) is not None,
       "olivia_task registers olivia_rx_push; olivia_rx_step feeds the conversion")
    from_task = reach(ff, ["olivia_task"])
    for name in ("olivia_rx_step", "olivia_rx_let_go", "olivia_rx_push"):
        where = []
        for orel in all_sources():
            orel = orel.replace(os.sep, "/")
            if orel == orx or name not in read(orel):
                continue
            for f, b in functions(read(orel)).items():
                if re.search(r"\b" + name + r"\s*\(", b):
                    where.append(orel + ":" + f)
        if name == "olivia_rx_push":
            ok(not where, "%s %s: the conversion's callback, called by name nowhere: %s" % (orx, name, where))
            continue
        ok(where and set(where) <= {fr + ":" + f for f in from_task}, "%s %s: called only from %s's olivia_task: %s"
           % (orx, name, fr, where))
print("test_tx_fp: %d modes: %s" % (len(modes), ", ".join(m.split("/")[-1] for m in modes)))
print("test_tx_fp: %d checks, %d failed" % (checks, failed))
sys.exit(1 if failed else 0)
