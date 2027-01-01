#!/usr/bin/env python3
"""The console's help for "tx region" lists exactly the band plans the
command takes.

"tx region NAME" takes the names of drivers/tx_guard.c's region_names[]
(tx_guard_region_of_name); the help and the "usage:" line a wrong word
gets are the tx row of remote/console.c's table. Canada's plan was added
to the first and not to the second: "tx region ca" worked, and the help,
and the usage line after a slip of the fingers, listed five plans without
it. A plan added or renamed later fails here until the help has it.

Also: wherever the screen's words tell the operator to type "tx region
a|b|c" (src/ui/lang/*.txt), every name of that list is one the command
takes.

    python3 tools/test_tx_region_help.py [SRC]

Prints "test_tx_region_help.py: N checks, M failed" (src/Makefile).
"""
import re
import sys
from pathlib import Path

SRC = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[1] / "src"
checks = failed = 0


def check(ok, what):
    global checks, failed
    checks += 1
    if not ok:
        failed += 1
        print("FAIL: " + what)
    return ok


def taken():
    """the names tx_guard_region_of_name() knows: region_names[]'s"""
    text = (SRC / "drivers" / "tx_guard.c").read_text(encoding="utf-8")
    m = re.search(r"region_names\[TXG_REGION_N\] = \{(.*?)\};", text, re.S)
    pairs = re.findall(r"\[(TXG_REGION_\w+)\]\s*=\s*\"([^\"]*)\"", m.group(1)) if m else []
    head = (SRC / "drivers" / "tx_guard.h").read_text(encoding="utf-8")
    m = re.search(r"enum(?:\s+\w+)?\s*\{([^}]*?)\bTXG_REGION_N\b", head, re.S)
    ids = re.findall(r"\b(TXG_REGION_\w+)\b", m.group(1)) if m else []
    return pairs, ids, text


def helped():
    """the words of "region [a|b|c]" in the tx row's arguments"""
    text = (SRC / "remote" / "console.c").read_text(encoding="utf-8")
    m = re.search(r"^\s*\{ \"tx\",\s*\"([^\"]*)\"", text, re.M)
    args = m.group(1) if m else ""
    m = re.search(r"\bregion \[([^\]]*)\]", args)
    return args, (m.group(1).split("|") if m else None)


def main():
    pairs, ids, guard = taken()
    names = [n for _, n in pairs]
    check(len(names) >= 2 and len(set(names)) == len(names), "tx_guard.c: region_names[] found, no name twice (%s)" % names)
    check(ids and sorted(ids) == sorted(i for i, _ in pairs),
          "tx_guard.c: a name for every plan of tx_guard.h (%s) and no other" % ", ".join(ids))
    check(re.search(r"tx_guard_region_of_name\(const char \*name\)\s*\{[^}]*word_is\(name, region_names\[r\]\)", guard) is not None,
          "tx_guard.c tx_guard_region_of_name(): a name is one of region_names[]")
    args, words = helped()
    if check(words is not None, "console.c: the tx row's \"region [..]\" found (%r)" % args[-60:]):
        check(len(set(words)) == len(words), "the help names no plan twice (%s)" % "|".join(words))
        for n in names:
            check(n in words, "\"tx region %s\" is taken, and the help does not list it (region [%s])" % (n, "|".join(words)))
        for w in words:
            check(w in names, "the help lists \"%s\", and \"tx region %s\" is not taken" % (w, w))
    said = 0
    for path in sorted((SRC / "ui" / "lang").glob("*.txt")):
        for key, text in re.findall(r"^(\w+)=(.*)$", path.read_text(encoding="utf-8"), re.M):
            for plans in re.findall(r"tx region ([a-z]+(?:\|[a-z]+)+)", text):
                said += 1
                for w in plans.split("|"):
                    check(w in names, "%s %s tells the operator to type \"tx region %s\", which is not taken" % (path.name, key, w))
    check(said >= 1, "ui/lang: a line that names \"tx region a|b|c\" found (else this part checks nothing)")
    print("test_tx_region_help.py: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
