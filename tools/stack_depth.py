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
only their own frame counts.

The build fails when TASK's worst case and MARGIN do not fit in its
STACK bytes, so that a decoder whose state is built on the stack (a Rust
struct returned by value: NAVTEX's Receiver::new, 2026-12-19) shows at
the build, not as "stack overflow in task dig" on the radio.

    stack_depth.py OBJDUMP ELF TASK STACK MARGIN_BYTES [--via F,G,...] [--stop F,...]

STACK is bytes, or FILE:NAME, the task's "#define NAME N" in FILE (N
words of 4 bytes, as xTaskCreate takes it), so the number is the
source's own.
"""
import re
import subprocess
import sys

HEAD = re.compile(r"^([0-9a-f]+) <([^>]+)>:$")
INSN = re.compile(r"^\s*[0-9a-f]+:\s+(\S+)\s*(.*)$")
TARGET = re.compile(r"<([^>+]+)(\+0x[0-9a-f]+)?>")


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
    """{function: [frame bytes, {callees}, indirect calls, dynamic frame]}"""
    funcs = {}
    cur = None
    for line in lines:
        m = HEAD.match(line)
        if m:
            cur = funcs.setdefault(m.group(2), [0, set(), 0, False])
            name = m.group(2)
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
                if t.group(1) != name:
                    cur[1].add(t.group(1))
            elif base == "blx":
                cur[2] += 1
        elif base == "bx" and args != "lr":
            cur[2] += 1
    return funcs


STOP = ("rtos_recover",)


def depth(funcs, root, stop=()):
    """(bytes, the path) of @root's deepest call chain, @stop's callees
    not followed; SystemExit on recursion or a run-time frame."""
    memo = {}
    stop = set(stop) | set(STOP)

    def go(f, on):
        if f in memo:
            return memo[f]
        if f in on:
            sys.exit("stack_depth: recursion, no bound: " + " -> ".join(on[on.index(f):] + [f]))
        info = funcs.get(f)
        if info is None:
            return (0, [f + "?"])
        if f in stop:
            return (info[0], [f])
        if info[3]:
            sys.exit("stack_depth: %s sizes its frame at run time: no bound" % f)
        best = (0, [])
        for c in sorted(info[1]):
            d = go(c, on + [f])
            if d[0] > best[0]:
                best = d
        memo[f] = (info[0] + best[0], [f] + best[1])
        return memo[f]

    return go(root, [])


def check(lines, task, stack, margin, via=(), stop=()):
    """0 and a report if @task fits @stack bytes with @margin; else 1."""
    funcs = parse(lines)
    if task not in funcs:
        return 1, "stack_depth: no function %s" % task
    used, path = depth(funcs, task, stop)
    extra, epath = 0, []
    for v in via:
        if v not in funcs:
            return 1, "stack_depth: no function %s (--via)" % v
        d = depth(funcs, v, stop)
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


def option(argv, name):
    """@argv without "@name LIST", and LIST's names"""
    if name not in argv or argv.index(name) + 1 >= len(argv):
        return argv, []
    i = argv.index(name)
    return argv[:i] + argv[i + 2:], [v for v in argv[i + 1].split(",") if v]


def main(argv):
    argv, via = option(argv, "--via")
    argv, stop = option(argv, "--stop")
    if len(argv) != 6:
        sys.exit(__doc__.strip().splitlines()[-1].strip())
    objdump, elf, task, stack, margin = argv[1], argv[2], argv[3], stack_bytes(argv[4]), int(argv[5], 0)
    out = subprocess.run([objdump, "-d", "--no-show-raw-insn", elf], check=True,
                         capture_output=True, text=True).stdout
    bad, text = check(out.splitlines(), task, stack, margin, via, stop)
    print(text)
    return bad


if __name__ == "__main__":
    sys.exit(main(sys.argv))
