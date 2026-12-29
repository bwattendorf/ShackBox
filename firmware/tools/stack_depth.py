#!/usr/bin/env python3
"""The most stack a task can use, from APP.BIN's code (objdump -d of the
.elf): each function's own frame (its pushes, vpushes and every
"sub sp, sp, #N", all added: an overestimate, never an under-) plus the
deepest of what it calls (bl, blx, and a branch into another function: a
tail call), down to the leaves. A call through a register is not seen:
the functions a task reaches that way (the decoders' callbacks) are
named with --via and the deepest of them is added on top, as if called
from the task's deepest point (one that --calls follows from its own caller
is not added again). Recursion, or a frame sized at run time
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
    stack_depth.py OBJDUMP ELF --all SRC MARGIN_BYTES [--via TASK=F,G,...] [--stop F,...] [--deep F=N,...] [--calls FILE]

STACK is bytes, or FILE:NAME, the task's "#define NAME N" in FILE (N
words of 4 bytes, as xTaskCreate takes it), so the number is the
source's own.

--all: every task the firmware makes, found in SRC's .c files
(xTaskCreate(FUNCTION, "name", WORDS, ...); not tests/, sim/, apps/,
boot/, third_party/), each against its own stack: WORDS a number, or a
#define in its file or a header of SRC. A stack that cannot be read, or a
task with no bound, fails as a task over its stack does: none is
skipped. A task not in ELF (not linked) is said and not counted.

--calls FILE (with --all): the calls through a pointer, followed as any
other call. A function a task reaches that calls through a register and is
not in FILE fails the task: a new hook can not go unseen (the online
update's, called by the remote task through card_ready and card_poll,
overflowed its 8 kB unseen, 2026-12-25). FILE's lines ("#": a comment):

    CALLER: TARGET ...      what CALLER may call through its pointers
    CALLER*: TARGET ...     the same, and CALLER is called again below itself
                            (an event's callback that sends an event): the
                            CALLERs with * are taken "nest N" deep in all, the
                            next one inside them as its own frame only
    ABOVE/CALLER: ...       below ABOVE, CALLER's targets are these, not its
                            own (a drawing sends drawing events only); the
                            nearest ABOVE counts
    nest N
    CALLER: -               nothing to follow (never set, or not from a task)
    absent: FUNCTION ...    not in the program: once one is, its callbacks
                            need a line

A function is its name (every one of that name), FILE.c:NAME
(a static one), or :NAME (the one that is not static); a CALLER may also be
~PART or have * and ? in it: every function so named that calls through a
pointer.
TARGET is a function; %OBJECT every function whose address is in that table
(of any file; * and ? match); &FUNCTION every one whose address FUNCTION
takes; ~PART every one whose address is taken with PART in its name, or one
with * and ? in it that so matches;
=F:N/TEXT the functions given as F's Nth argument (from 1) anywhere in SRC,
in calls with TEXT in them (/TEXT may be left out; a TEXT that begins
LV_EVENT_ also takes the calls that name no event, or LV_EVENT_ALL). A
helper that hands its own parameter on to F (key(), box()) is followed: what
its callers give it counts, to any depth. =F:N@G: only the calls that stand
in the function G. A name not in ELF is an error, but not with ? before it.

So that the list can not go stale in silence, a function whose address the
program holds and that no task reaches is an error too: some pointer's line
misses it. What no task runs is said, with why, in lines

    unreached: FUNCTION ...     (as a CALLER: * ? FILE.c:NAME ~PART; and
                                FILE.c:* or %OBJECT, held only by it). One
                                named here that a task does reach is an error

    only TASK: FUNCTION ...     (* ? as above) a task other than TASK that
                                reaches one fails: LVGL is the gui task's
    any task: FUNCTION ...      but not these of them (plain sums, no state)
"""
import ast
import bisect
import fnmatch
import os
import re
import struct
import subprocess
import sys

USAGE = ("stack_depth.py OBJDUMP ELF TASK STACK MARGIN_BYTES [--via F,G,...] [--stop F,...] [--call F,...] "
         "[--deep F=N,...]\n"
         "stack_depth.py OBJDUMP ELF --all SRC MARGIN_BYTES [--via TASK=F,G,...] [--stop F,...] "
         "[--deep F=N,...] [--calls FILE]")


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


class Calls:
    """--calls: @edges {caller: [targets]}, @nested the callers with *,
    @inner {above: {caller: [targets]}}, @nest, @only {task: {functions no
    other task may reach}}, @unreached the functions no task runs"""

    def __init__(self):
        self.edges, self.nested, self.inner, self.nest = {}, set(), {}, 1
        self.only, self.unreached, self.named = {}, set(), set()


def base(f):
    """a static function's name without the compiler's additions"""
    return f if f.startswith("_R") else re.sub(r"(\.(constprop|isra|part|cold)(\.\d+)?)+$", "", f.split("@")[0])


MOVE = re.compile(r"^\s*[0-9a-f]+:\s+(movw|movt|mov)\w*\s+(\w+), #(\d+)")


def is_text(word):
    """a word whose four bytes are all of a text (its end's 0 too)"""
    return all(32 <= b < 127 or b in (0, 9, 10, 13) for b in struct.pack("<I", word))


def all_text(words, at, start, size):
    """the object of @size bytes at @start (in the section @words at @at) is
    a pool of texts: big, and hardly a word that no text could have (a
    degree sign's)"""
    i, j = (start - at + 3) // 4, (start + size - at) // 4
    return j - i >= 64 and sum(map(is_text, words[max(0, i):j])) * 10 >= (j - i) * 9


def runs_on(words, i, key):
    """a text begun before word @i goes on into it: the word before it (the
    first before it that is no function's address, a table has them in a
    row) does not end in a 0. A pointer whose bytes all happen to be
    letters stands after a 0: LVGL's {compare, 0, free} beside its text
    "IMAGE_HEADER" is 42"  0  2"  (2026-12-29). A text that begins right
    at @i counts as a pointer: one too many is checked, not missed"""
    i -= 1
    while i >= 0 and words[i] in key:
        i -= 1
    return i >= 0 and words[i] >> 24 != 0


def addresses(lines, elf):
    """{function: {holder}}: each function whose address the program holds
    as a value, with who holds it: "%" and a table's name, or a function's;
    and {function: its file}"""
    heads = {}
    for line in lines:
        m = HEAD.match(line)
        if m:
            heads[int(m.group(1), 16)] = m.group(2)
    count = {}
    for n in heads.values():
        count[n] = count.get(n, 0) + 1
    key = {a: (n if count[n] == 1 else "%s@%x" % (n, a)) for a, n in heads.items()}
    key.pop(0x20202020, None)           # four spaces of a text, not the function that came to lie there (2026-12-28)
    taken = {}
    cur, low = None, {}
    for line in lines:
        m = HEAD.match(line)
        if m:
            cur, low = m.group(2), {}
            continue
        m = MOVE.match(line)
        if not m:
            continue
        op, reg, v = m.group(1), m.group(2), int(m.group(3))
        if op != "movt":
            low[reg] = v
        elif reg in low and (low[reg] | v << 16) in key:
            taken.setdefault(key[low[reg] | v << 16], set()).add(cur)
    if elf is None:
        return taken, {}
    files = {}
    shoff, = struct.unpack_from("<I", elf, 32)
    size, n = struct.unpack_from("<HH", elf, 46)
    secs = [struct.unpack_from("<10I", elf, shoff + i * size) for i in range(n)]
    objs = []
    for s in secs:
        if s[1] != 2:                               # the symbols: tables and functions with their sizes
            continue
        names = secs[s[6]][4]
        name = ""
        for i in range(s[5] // 16):
            a, v, sz, info, _, _ = struct.unpack_from("<IIIBBH", elf, s[4] + 16 * i)
            what = elf[names + a:elf.index(b"\0", names + a)].decode()
            if info & 15 == 4:                      # the file of the local ones after it
                name = os.path.basename(what)
            if info & 15 in (1, 2) and sz:
                objs.append((v, sz, "%" * (info & 15 == 1) + what))
                if info & 15 == 2 and v & ~1 in key:    # (a constant among the code is none)
                    files[key[v & ~1]] = name if info >> 4 == 0 else ""
    objs.sort()
    at = [o[0] for o in objs]
    for s in secs:
        if s[1] != 1 or not s[2] & 2:               # in the program, with contents
            continue
        words = struct.unpack_from("<%dI" % (s[5] // 4), elf, s[4])
        for i, w in enumerate(words):
            if w in key:
                a = s[3] + 4 * i
                k = bisect.bisect_right(at, a) - 1
                inside = k >= 0 and a < objs[k][0] + objs[k][1]
                if all(is_text(x) for x in words[max(0, i - 2):i + 3]) and (
                        all_text(words, s[3], *objs[k][:2]) if inside else runs_on(words, i, key)):
                    continue                        # 'lu" ' in a format is 0x2022756c, 'Hz  ' in lang_en_pool 0x20207a48
                taken.setdefault(key[w], set()).add(objs[k][2] if inside else "?")
    return {f: hs for f, hs in taken.items() if f in files}, files


def args_of(text, at):
    """the arguments of the call whose "(" is at @at, and its text"""
    depth_, args, start = 0, [], at + 1
    for i in range(at, min(len(text), at + 2000)):
        c = text[i]
        if c in "([{":
            depth_ += 1
        elif c in ")]}":
            depth_ -= 1
            if not depth_:
                return args + [text[start:i].strip()], text[at:i + 1]
        elif c == "," and depth_ == 1:
            args.append(text[start:i].strip())
            start = i + 1
    return [], ""


COMMENT = re.compile(r"/\*.*?\*/|//[^\n]*", re.S)
DEFINED = re.compile(r"^(?!#)(?:[\w*]+[ \t]+)*?(static[ \t]+)?(?:[\w*]+[ \t]+)*\**(\w+)\(([^;{}]*)\)\s*\{", re.M)


class Given:
    """what the sources give as a function's argument (=F:N)"""

    def __init__(self, texts):
        self.files = []                             # (text, [(start, end, name, parameters, static)])
        for t in texts:
            t = COMMENT.sub(" ", t)
            defs = []
            for m in DEFINED.finditer(t):
                end = t.find("\n}", m.end())
                names = [re.sub(r"\[.*", "", a).strip() for a in args_of(t, m.start(3) - 1)[0]]
                # a parameter's name: its last word, or the one in "(*name)"
                names = [(re.findall(r"\(\s*\*\s*(\w+)\s*\)", a) or re.findall(r"\w+", a) or [""])[-1 if "(" not in a else 0]
                         for a in names]
                defs.append((m.start(), len(t) if end < 0 else end, m.group(2), names, "static" in m.group(0).split("(")[0]))
            self.files.append((t, defs))

    def words(self, name, n, text="", only=None, seen=None, within=""):
        """every name in argument @n (from 1) of the calls of @name with
        @text in them, a helper's callers' in its parameter's place; @within:
        only the calls that stand in that function"""
        seen = set() if seen is None else seen
        if (name, n, text, only, within) in seen:
            return set()
        seen.add((name, n, text, only, within))
        out = set()
        for i, (t, defs) in enumerate(self.files):
            if only is not None and i != only or name not in t:
                continue
            for c in re.finditer(r"\b%s\s*\(" % re.escape(name), t):
                if any(d[0] <= c.start() < d[1] and d[2] == name and c.start() < t.find("{", d[0]) for d in defs):
                    continue                        # its own definition
                args, whole = args_of(t, c.end() - 1)
                if len(args) < n:
                    continue
                if text and text not in whole and not (
                        text.startswith("LV_EVENT_") and ("LV_EVENT_" not in whole or "LV_EVENT_ALL" in whole)):
                    continue
                inside = [d for d in defs if d[0] <= c.start() < d[1]]
                if within and not (inside and inside[-1][2] == within):
                    continue
                for w in re.findall(r"(?<![\w.>])[A-Za-z_]\w*", args[n - 1]):
                    if inside and w in inside[-1][3]:
                        d = inside[-1]
                        out |= self.words(d[2], d[3].index(w) + 1, "", i if d[4] else None, seen)
                    else:
                        out.add(w)
        return out


def sources(src):
    out = []
    for top, dirs, names in os.walk(src):
        dirs[:] = sorted(d for d in dirs if d not in SKIP_DIRS)
        for n in sorted(names):
            if n.endswith(".c"):
                with open(os.path.join(top, n), errors="replace") as f:
                    out.append(f.read())
    return out


def read_calls(text, funcs, taken, src=(), files=None):
    """--calls FILE's @text as Calls; SystemExit on a name not known"""
    calls = Calls()
    given = Given(src)
    byname = {}
    for f in funcs:
        byname.setdefault(base(f), set()).add(f)
        byname.setdefault(f, set()).add(f)
        if f in (files or {}):
            byname.setdefault("%s:%s" % (files[f], base(f)), set()).add(f)
    missing = []

    def bad(why):
        sys.exit("stack_depth: --calls: " + why)

    def functions(word):
        maybe = word.startswith("?")
        w = word.lstrip("?")
        if w[0] == "%":
            got = {f for f, hs in taken.items() if any(fnmatch.fnmatchcase(h.split(".")[0], w) for h in hs)}
        elif w[0] == "&":
            got = {f for f, hs in taken.items() if any(base(h) == w[1:] for h in hs)}
        elif w[0] == "~":
            got = {f for f in taken if w[1:] in f}
        elif w[0] == "=":
            m = re.fullmatch(r"=(\w+):(\d+)(?:@(\w+))?(?:/(.*))?", w)
            if not m:
                bad("%s: =F:N, =F:N@G or =F:N/TEXT" % w)
            got = {f for a in given.words(m.group(1), int(m.group(2)), m.group(4) or "", within=m.group(3) or "")
                   for f in byname.get(a, ()) if f in taken}
        elif re.search(r"[*?]", w):
            got = {f for f in taken if fnmatch.fnmatchcase(base(f), w)}
        else:
            got = byname.get(w, set())
        if not got and not maybe:
            missing.append(word)
        return got

    def named(who):
        """the functions of a CALLER's kind of name"""
        if who[0] == "~":
            return {f for f in funcs if who[1:] in f}
        if who[0] == "%":
            return {f for f, hs in taken.items() if all(fnmatch.fnmatchcase(h.split(".")[0], who) for h in hs)}
        name, _, fn = who.rpartition(":")
        if re.search(r"[*?]", who):
            return {f for f in funcs if fnmatch.fnmatchcase(base(f), fn) and
                    (not name or fnmatch.fnmatchcase((files or {}).get(f, ""), name))}
        return byname.get(who, set())

    lines = [(i, ln.split("#")[0].strip()) for i, ln in enumerate(text.split("\n"), 1)]
    joined = []
    for i, ln in lines:
        if not ln:
            continue
        if re.match(r"(\S+: |\S+:$|nest |only \w+: |any task: )", ln):
            joined.append(ln)
        elif joined:
            joined[-1] += " " + ln
        else:
            bad("line %d" % i)
    anywhere = set()
    for ln in joined:
        if ln.startswith("nest "):
            calls.nest = int(ln.split()[1])
            continue
        who, _, what = ln.partition(": ")
        if who == "absent":
            here = [w for w in what.split() if w in byname]
            if here:
                bad("%s now in the program: say what it calls through its pointers" % " ".join(here))
            continue
        if who in ("unreached", "any task") or who.startswith("only "):
            fs = set()
            for w in what.split():
                got = named(w.lstrip("?"))
                if not got and w[0] != "?":
                    missing.append(w)
                fs |= got
            if who == "unreached":
                calls.unreached |= {f for f in fs if f in taken}
                calls.named |= {f for w in what.split() if not re.search(r"[~%*?]", w) for f in named(w)}
            elif who == "any task":
                anywhere |= fs
            else:
                calls.only.setdefault(who.split()[1], set()).update(fs)
            continue
        got = set()
        for w in what.split():
            if w != "-":
                got |= functions(w)
        maybe, who = who.startswith("?"), who.lstrip("?")
        nested, who = who.endswith("*"), who.rstrip("*")
        above, _, below = who.partition("/")
        who = below or above
        if who[0] == "~":
            fs = {f for f in funcs if who[1:] in f}
        elif re.search(r"[*?]", who):
            fs = {f for f in funcs if fnmatch.fnmatchcase(base(f), who)}
        else:
            fs = byname.get(who, set())
        fs = {f for f in fs if funcs[f][2]}         # the ones that do call through a pointer
        if not fs and not maybe:
            missing.append(who + ":")
        for f in fs:
            if below:
                for a in byname.get(above, ()):
                    calls.inner.setdefault(a, {}).setdefault(f, set()).update(got)
                if above not in byname:
                    missing.append(above + "/")
                continue
            calls.edges.setdefault(f, set()).update(got)
            if nested:
                calls.nested.add(f)
    if missing:
        bad("not in the program: " + " ".join(missing))
    for fs in calls.only.values():
        fs -= anywhere
    calls.held = set(taken)
    return calls


def why(funcs, root, calls, to, stop=()):
    """the shortest way from @root to @to"""
    came = ways(funcs, root, calls, stop)
    at = next((x for x in came if x[0] == to), None)
    way = []
    while at:
        way.append(base(at[0]))
        at = came[at]
    return " > ".join(reversed(way)) or "?"


def whole(funcs, roots, calls, stop=()):
    """what --calls says of all the tasks (@roots) together, as error
    lines: only TASK's functions reached by another; a function whose address
    is held and that none reaches; an "unreached" one that a task does"""
    out, reached = [], set(roots)
    for r in roots:
        seen = undeclared(funcs, r, calls, stop)[1]
        reached |= seen
        for t, fs in sorted(calls.only.items()):
            if r != t and seen & fs:
                got = sorted(seen & fs)
                # the first of them on each way: what the task itself calls
                tops = sorted({f for (f, _), up in ways(funcs, r, calls, stop).items() if f in fs and up and up[0] not in fs})
                for f in tops or got[:1]:
                    out.append("only %s may call %s, but %s does: %s" % (t, base(f), r, why(funcs, r, calls, f, stop)))
    lost = sorted(f for f in calls.held if f in funcs and f not in reached and f not in calls.unreached)
    if lost:
        out.append("%d function(s) called through a pointer that no task reaches here: name them where the pointer is "
                   "called, or in unreached: %s" % (len(lost), " ".join(lost)))
    wrong = sorted(calls.named & reached)
    if wrong:
        out.append("unreached, but a task reaches: %s" % " ".join(wrong))
    return out


def ways(funcs, root, calls, stop=()):
    """{(function, its nearest ABOVE): the one it came from} of all @root
    reaches, by calls or by --calls' pointers, nearest first"""
    stop = set(stop) | set(STOP)
    came, todo = {(root, None): None}, [(root, None)]
    for at in todo:
        f, above = at
        if f not in funcs or f in stop:
            continue
        here = f if f in calls.inner else above
        targets = calls.inner.get(above, {}).get(f, calls.edges.get(f, ()))
        for c in sorted(set(funcs[f][1]) | set(targets)):
            if (c, here) not in came:
                came[c, here] = at
                todo.append((c, here))
    return came


def undeclared(funcs, root, calls, stop=()):
    """(the functions @root reaches, by calls or by --calls' pointers, that
    call through a register and are not in --calls; all it reaches)"""
    out, seen = set(), set()
    for f, above in ways(funcs, root, calls, stop):
        if f not in funcs or f in set(stop) | set(STOP):
            continue
        seen.add(f)
        if funcs[f][2] and f not in calls.edges and f not in calls.inner.get(above, {}):
            out.add(f)
    return sorted(out), seen


def depth_calls(funcs, root, calls, stop=(), deep=None):
    """depth(), with @calls' pointers followed too. A loop's more turns
    (--deep) are added where the loop is entered, so a task's path that does
    not go through it does not pay for it."""
    stop = set(stop) | set(STOP)
    deep = deep or {}
    memo = {}

    def turns(loop):
        return max(max([deep.get(base(x), 0)] + [k for d, k in deep.items() if d[0] == "~" and d[1:] in x])
                   for x in loop)

    def go(f, left, above, on, at):
        """(bytes, path, the outermost entry of @on it goes back to);
        @above: the nearest function with --calls' ABOVE/CALLER lines"""
        key = (f, left, above)
        if key in memo:
            return memo[key] + (len(on),)
        if key in at:
            i = at[key]
            loop = [x[0] for x in on[i:]]
            n = turns(loop)
            if not n:
                raise NoBound("stack_depth: recursion, no bound: " + " -> ".join(loop + [f]))
            more = sum(funcs[x][0] for x in loop) * (n - 1)
            on[i][1] = max(on[i][1], more)
            return 0, [f + " (again)"], i
        info = funcs.get(f)
        if info is None:
            return 0, [f + "?"], len(on)
        if f in stop:
            return info[0], [f], len(on)
        if info[3]:
            raise NoBound("stack_depth: %s sizes its frame at run time: no bound" % f)
        me = len(on)
        on.append([f, 0])
        at[key] = me
        best, back = (0, []), me
        nxt = []
        if f not in calls.nested or left > 0:
            below = left - (f in calls.nested)
            here = f if f in calls.inner else above
            targets = calls.inner.get(above, {}).get(f, calls.edges.get(f, ()))
            nxt = [(c, below, here) for c in set(info[1]) | set(targets)]
        for c, k, m in sorted(nxt, key=lambda x: x[0]):
            d = go(c, k, m, on, at)
            back = min(back, d[2])
            if d[0] > best[0]:
                best = d[:2]
        more = on.pop()[1]
        del at[key]
        out = (info[0] + best[0] + more, [f] + best[1] + (["(%s's loop: %d more)" % (f, more)] if more else []))
        if back >= me:                      # nothing below goes back above it: the same from everywhere
            memo[key] = out
        return out + (min(back, me),) if back < me else out + (me,)

    used, path, _ = go(root, calls.nest, None, [], {})
    return used, path


def check(lines, task, stack, margin, via=(), stop=(), funcs=None, deep=None, call=(), calls=None):
    """0 and a report if @task fits @stack bytes with @margin; else 1."""
    if funcs is None:
        funcs = parse(lines)
    if task not in funcs:
        return 1, "stack_depth: no function %s" % task
    if calls:
        out, reached = undeclared(funcs, task, calls, stop)
        if out:
            return 1, ("stack_depth: task %s calls through a pointer in %s: say what, in --calls' file"
                       % (task, ", ".join(out)))
        used, path = depth_calls(funcs, task, calls, stop, deep)
    else:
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
        if calls and v in reached:      # counted where it is called: not again at the deepest point
            continue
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


def check_all(lines, tasks, margin, via=None, stop=(), deep=None, calls=None):
    """(failures, report lines) for every task of @tasks (tasks_in);
    @calls: f(funcs) giving --calls' Calls"""
    funcs = parse(lines)
    calls = calls(funcs) if calls else None
    bad, text = 0, []
    if calls:
        for t in whole(funcs, [t[0] for t in tasks if t[0] in funcs], calls, stop):
            bad += 1
            text.append("stack_depth: FAIL " + t)
    for fn, name, w, path in tasks:
        if fn not in funcs:
            text.append("stack_depth: task %s (%s, %s): not linked, not counted" % (name, fn, path))
            continue
        if w is None:
            bad += 1
            text.append("stack_depth: FAIL task %s (%s, %s): its stack size not read" % (name, fn, path))
            continue
        try:
            b, t = check(lines, fn, 4 * w, margin, (via or {}).get(fn, ()), stop, funcs, deep, (), calls)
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
        argv, cfile = option(argv, "--calls")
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
        lines = out.splitlines()
        calls = None
        if cfile:
            with open(cfile[0]) as f:
                text = f.read()
            with open(elf, "rb") as f:
                taken, files = addresses(lines, f.read())
            calls = lambda funcs: read_calls(text, funcs, taken, sources(src), files)  # noqa: E731
        sys.setrecursionlimit(20000)
        bad, text = check_all(lines, tasks, margin, via, stop, deep, calls)
        print("\n".join(text))
        print("stack_depth: %d tasks, %d over their stack%s" % (
            len(tasks), sum(t.startswith("stack_depth: FAIL ") for t in text[len(text) - len(tasks):]),
            "" if not bad else "; %d errors" % bad))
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
