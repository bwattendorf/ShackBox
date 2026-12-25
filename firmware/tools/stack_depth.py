#!/usr/bin/env python3
"""The most stack a task can use, from APP.BIN's code (objdump -d of the
.elf): each function's own frame (its pushes, vpushes and every
"sub sp, sp, #N", all added: an overestimate, never an under-) plus the
deepest of what it calls (bl, blx, and a branch into another function: a
tail call), down to the leaves. A call through a register is not seen:
the functions a task reaches that way (the decoders' callbacks) are
named with --via and the deepest of them is added on top, as if called
from the task's deepest point. Recursion, or a frame sized at run time
("sub sp, sp, rN"), is an error: no bound. Not followed (--stop, and
always rtos_recover, which goes on to a fresh stack of its own: start.S):
only their own frame counts. --deep F=N: a recursion through F (the
screen's objects drawn inside each other: LVGL's refr_obj) is taken N
deep, its loop's frames counted N - 1 times more; any other is an error.
F "~PART": any function with PART in its name (Rust's mangled ones: core's
sorts, whose depth the length sorted bounds).

The build fails when TASK's worst case and MARGIN do not fit in its
STACK bytes, so that a decoder whose state is built on the stack (a Rust
struct returned by value: NAVTEX's Receiver::new, 2026-12-19) shows at
the build, not as "stack overflow in task dig" on the radio.

--call: functions the task calls through a pointer from near its top (a
card app's page: the kit's gui task calls app_def's): the task's own frame
and the deepest of them, if that is more than what the code shows; its
callers in between (a loop's pass) are in the margin.

    stack_depth.py OBJDUMP ELF TASK STACK MARGIN_BYTES [--via F,G,...] [--stop F,...] [--call F,...] [--deep F=N,...]
    stack_depth.py OBJDUMP ELF --all SRC MARGIN_BYTES [--via TASK=F,G,...] [--stop F,...] [--deep F=N,...]

STACK is bytes, or FILE:NAME, the task's "#define NAME N" in FILE (N
words of 4 bytes, as xTaskCreate takes it), so the number is the
source's own.

--all: every task the firmware makes, found in SRC's .c files
(xTaskCreate(FUNCTION, "name", WORDS, ...); not tests/, sim/, apps/,
boot/, third_party/), each against its own stack: WORDS a number, or a
#define in its file or a header of SRC. A stack that cannot be read, or a
task with no bound, fails as a task over its stack does: none is
skipped. A task not in ELF (not linked) is said and not counted.
"""
import ast
import os
import re
import subprocess
import sys

USAGE = ("stack_depth.py OBJDUMP ELF TASK STACK MARGIN_BYTES [--via F,G,...] [--stop F,...] [--call F,...] "
         "[--deep F=N,...]\n"
         "stack_depth.py OBJDUMP ELF --all SRC MARGIN_BYTES [--via TASK=F,G,...] [--stop F,...] "
         "[--deep F=N,...]")


class NoBound(SystemExit):
    """recursion, or a frame sized at run time: no bound"""

HEAD = re.compile(r"^([0-9a-f]+) <([^>]+)>:$")
INSN = re.compile(r"^\s*[0-9a-f]+:\s+(\S+)\s*(.*)$")
TARGET = re.compile(r"([0-9a-f]+)\s+<([^>+]+)(\+0x([0-9a-f]+))?>")


def regs(text):
    """How many registers a {r4, r5-r7, lr} list names."""
    inner = text[text.find("{") + 1:text.find("}")]
    n = 0
    for part in inner.split(","):
        part = part.strip()
        if "-" in part:
            a, b = part.split("-")
            n += int(re.sub(r"\D", "", b)) - int(re.sub(r"\D", "", a)) + 1
        elif part:
            n += 1
    return n


def parse(lines):
    """{function: [frame bytes, {callees}, indirect calls, dynamic frame]},
    a function by its name, or NAME@ADDRESS where two have the name (the
    static start() of two files: never one function); a call is matched
    by the address it goes to"""
    heads = {}
    for line in lines:
        m = HEAD.match(line)
        if m:
            heads[int(m.group(1), 16)] = m.group(2)
    count = {}
    for n in heads.values():
        count[n] = count.get(n, 0) + 1
    key_at = {a: (n if count[n] == 1 else "%s@%x" % (n, a)) for a, n in heads.items()}
    funcs = {}
    cur = None
    for line in lines:
        m = HEAD.match(line)
        if m:
            me = key_at[int(m.group(1), 16)]
            cur = funcs.setdefault(me, [0, set(), 0, False])
            continue
        m = INSN.match(line)
        if not m or cur is None:
            continue
        op, args = m.group(1), m.group(2).split(";")[0].strip()
        base = re.sub(r"(eq|ne|cs|hs|cc|lo|mi|pl|vs|vc|hi|ls|ge|lt|gt|le|al)$", "", op)
        if base in ("push", "stmdb", "stmfd") and (base == "push" or args.startswith("sp!")):
            cur[0] += 4 * regs(args)
        elif base == "vpush":
            cur[0] += 8 * regs(args) if "d" in args else 4 * regs(args)
        elif base == "str" and re.search(r"\[sp, #-(\d+)\]!", args):
            cur[0] += int(re.search(r"\[sp, #-(\d+)\]!", args).group(1))
        elif base in ("sub", "subs") and re.match(r"sp, sp, ", args):
            k = re.match(r"sp, sp, #(\d+)", args)
            if k:
                cur[0] += int(k.group(1))
            else:
                cur[3] = True
        elif base in ("bl", "blx", "b"):
            t = TARGET.search(args)
            if t:
                entry = int(t.group(1), 16) - int(t.group(4) or "0", 16)
                if entry in key_at:
                    to = key_at[entry]
                elif count.get(t.group(2)) == 1:
                    to = t.group(2)             # an address not seen: by its (one) name
                else:
                    to = t.group(2) + "?"
                if to != me:
                    cur[1].add(to)
            elif base == "blx":
                cur[2] += 1
        elif base == "bx" and args != "lr":
            cur[2] += 1
    return funcs


STOP = ("rtos_recover",)

# GCC's clone suffixes on a split/specialised function (refr_obj.part.0,
# foo.constprop.1, bar.isra.0, baz.cold): the clone is the same function, so
# a --deep key written for the base name must still bound a recursion through
# the clone. Newer toolchains (gcc 13) emit these where 9-2020 did not.
_CLONE = re.compile(r"\.(?:part|constprop|isra|cold|lto_priv)(?:\.\d+)*")


def deep_base(name):
    """A function's base name for --deep matching: its address tag (foo@...)
    and any GCC clone suffixes removed."""
    return _CLONE.sub("", name.split("@")[0])


def depth(funcs, root, stop=(), deep=None):
    """(bytes, the path) of @root's deepest call chain, @stop's callees
    not followed, a recursion through a function of @deep ({F: N}) taken
    N deep; NoBound on any other recursion or a run-time frame."""
    memo = {}
    stop = set(stop) | set(STOP)
    deep = deep or {}
    loops = []

    def go(f, on):
        if f in memo:
            return memo[f]
        if f in on:
            loop = on[on.index(f):]
            n = max(max([deep.get(deep_base(x), 0)] + [k for d, k in deep.items() if d[0] == "~" and d[1:] in x])
                    for x in loop)
            if not n:
                raise NoBound("stack_depth: recursion, no bound: " + " -> ".join(loop + [f]))
            loops.append((sum(funcs[x][0] for x in loop) * (n - 1), loop, n))
            return (0, [f + " (again)"])
        info = funcs.get(f)
        if info is None:
            return (0, [f + "?"])
        if f in stop:
            return (info[0], [f])
        if info[3]:
            raise NoBound("stack_depth: %s sizes its frame at run time: no bound" % f)
        best = (0, [])
        for c in sorted(info[1]):
            d = go(c, on + [f])
            if d[0] > best[0]:
                best = d
        memo[f] = (info[0] + best[0], [f] + best[1])
        return memo[f]

    used, path = go(root, [])
    if loops:
        more, loop, n = max(loops, key=lambda x: x[0])
        used += more
        path = path + ["(%s) x %d" % (" > ".join(loop), n)]
    return used, path


def check(lines, task, stack, margin, via=(), stop=(), funcs=None, deep=None, call=()):
    """0 and a report if @task fits @stack bytes with @margin; else 1."""
    if funcs is None:
        funcs = parse(lines)
    if task not in funcs:
        return 1, "stack_depth: no function %s" % task
    used, path = depth(funcs, task, stop, deep)
    for c in call:
        if c not in funcs:
            return 1, "stack_depth: no function %s (--call)" % c
        d = depth(funcs, c, stop, deep)
        if funcs[task][0] + d[0] > used:
            used, path = funcs[task][0] + d[0], [task] + d[1]
    extra, epath = 0, []
    for v in via:
        if v not in funcs:
            return 1, "stack_depth: no function %s (--via)" % v
        d = depth(funcs, v, stop, deep)
        if d[0] > extra:
            extra, epath = d
    worst = used + extra
    text = ("stack_depth: task %s at most %d bytes of %d (%d left, %d wanted): %s%s"
            % (task, worst, stack, stack - worst, margin, " > ".join(path),
               (" + " + " > ".join(epath)) if epath else ""))
    return (0 if worst + margin <= stack else 1), text


def stack_bytes(arg):
    """STACK as bytes: a number, or FILE:NAME (#define NAME words)"""
    if ":" not in arg:
        return int(arg, 0)
    path, name = arg.rsplit(":", 1)
    with open(path) as f:
        m = re.search(r"^#define\s+%s\s+(\d+)\b" % re.escape(name), f.read(), re.M)
    if not m:
        sys.exit("stack_depth: no #define %s in %s" % (name, path))
    return 4 * int(m.group(1))


CREATE = re.compile(r'xTaskCreate\s*\(\s*(\w+)\s*,\s*"([^"]*)"\s*,\s*([^,]+?)\s*,')
SKIP_DIRS = {"tests", "sim", "apps", "boot", "third_party", "build"}


def words(expr, defines):
    """the value of @expr (a number, a #define of @defines, + - * / and
    brackets of them), or None"""
    seen = 0
    expr = re.sub(r"\b(\d+)[uUlL]+\b", r"\1", expr)
    while seen < 8:
        names = re.findall(r"\b[A-Za-z_]\w*", expr)
        if not names:
            break
        for n in names:
            if n not in defines:
                return None
            expr = re.sub(r"\b%s\b" % n, "(%s)" % defines[n], expr)
        seen += 1
    expr = re.sub(r"/\*.*?\*/", "", expr)
    expr = re.sub(r"\b(\d+)[uUlL]+\b", r"\1", expr)
    if not re.fullmatch(r"[\d\s()+\-*/]+", expr):
        return None
    try:
        node = ast.parse(expr.replace("/", "//"), mode="eval")
        return int(eval(compile(node, "<stack>", "eval"), {"__builtins__": {}}))
    except (SyntaxError, ValueError, ZeroDivisionError):
        return None


def defines_of(text):
    """{NAME: its text} of a file's object-like #defines"""
    out = {}
    for m in re.finditer(r"^#define\s+(\w+)[ \t]+([^\n]*)$", text, re.M):
        out[m.group(1)] = re.sub(r"/\*.*|//.*", "", m.group(2)).strip()
    return out


def tasks_in(src):
    """[(function, name, words or None, file)] of every xTaskCreate under @src"""
    headers, found = {}, []
    files = []
    for top, dirs, names in os.walk(src):
        dirs[:] = sorted(d for d in dirs if d not in SKIP_DIRS)
        for n in sorted(names):
            if n.endswith(".h"):
                with open(os.path.join(top, n), errors="replace") as f:
                    headers.update(defines_of(f.read()))
            elif n.endswith(".c"):
                files.append(os.path.join(top, n))
    for path in files:
        with open(path, errors="replace") as f:
            text = f.read()
        local = dict(headers)
        local.update(defines_of(text))
        for m in CREATE.finditer(text):
            found.append((m.group(1), m.group(2), words(m.group(3), local), os.path.relpath(path, src)))
    return found


def check_all(lines, tasks, margin, via=None, stop=(), deep=None):
    """(failures, report lines) for every task of @tasks (tasks_in)"""
    funcs = parse(lines)
    bad, text = 0, []
    for fn, name, w, path in tasks:
        if fn not in funcs:
            text.append("stack_depth: task %s (%s, %s): not linked, not counted" % (name, fn, path))
            continue
        if w is None:
            bad += 1
            text.append("stack_depth: FAIL task %s (%s, %s): its stack size not read" % (name, fn, path))
            continue
        try:
            b, t = check(lines, fn, 4 * w, margin, (via or {}).get(fn, ()), stop, funcs, deep)
        except NoBound as e:
            b, t = 1, str(e.code)
        bad += b
        text.append(("stack_depth: FAIL " if b else "stack_depth: ") + "%s (%s): " % (name, path) +
                    t.replace("stack_depth: ", "", 1))
    return bad, text


def option(argv, name):
    """@argv without "@name LIST", and LIST's names"""
    if name not in argv or argv.index(name) + 1 >= len(argv):
        return argv, []
    i = argv.index(name)
    return argv[:i] + argv[i + 2:], [v for v in argv[i + 1].split(",") if v]


def deep_of(names):
    """--deep's F=N words as {F: N}"""
    deep = {}
    for d in names:
        name, _, n = d.partition("=")
        if not n.isdigit() or int(n) < 1:
            sys.exit("stack_depth: --deep %s: F=N, N at least 1" % d)
        deep[name] = int(n)
    return deep


def main(argv):
    if "--all" in argv:
        i = argv.index("--all")
        argv = argv[:i] + argv[i + 1:]
        vias = []
        while "--via" in argv:
            argv, v = option(argv, "--via")
            vias.append(v)
        argv, stop = option(argv, "--stop")
        argv, deeps = option(argv, "--deep")
        deep = deep_of(deeps)
        if len(argv) != 5:
            sys.exit(USAGE)
        via = {}
        for v in vias:
            if v and "=" in v[0]:
                fn, first = v[0].split("=", 1)
                via[fn] = [first] + v[1:]
        objdump, elf, src, margin = argv[1], argv[2], argv[3], int(argv[4], 0)
        out = subprocess.run([objdump, "-d", "--no-show-raw-insn", elf], check=True,
                             capture_output=True, text=True).stdout
        tasks = tasks_in(src)
        if not tasks:
            print("stack_depth: no xTaskCreate in %s" % src)
            return 1
        bad, text = check_all(out.splitlines(), tasks, margin, via, stop, deep)
        print("\n".join(text))
        print("stack_depth: %d tasks, %d over their stack" % (len(tasks), bad))
        return 1 if bad else 0
    argv, via = option(argv, "--via")
    argv, stop = option(argv, "--stop")
    argv, call = option(argv, "--call")
    argv, deeps = option(argv, "--deep")
    if len(argv) != 6:
        sys.exit(USAGE)
    objdump, elf, task, stack, margin = argv[1], argv[2], argv[3], stack_bytes(argv[4]), int(argv[5], 0)
    out = subprocess.run([objdump, "-d", "--no-show-raw-insn", elf], check=True,
                         capture_output=True, text=True).stdout
    bad, text = check(out.splitlines(), task, stack, margin, via, stop, None, deep_of(deeps), call)
    print(text)
    return bad


if __name__ == "__main__":
    sys.exit(main(sys.argv))
