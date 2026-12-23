#!/usr/bin/env python3
"""FreeDV's call text (#107, 2026-12-23 review): fdv_status.text is written
by the voc task (modes/fdv.c on_text) while the screen and the console
read it. Its readers are FREEDV builds only (no host build of them), so
this reads the source: the writer marks the write (text_seq odd, then
even), and no reader outside modes/fdv.c and modes/fdv.h touches
fdv_status.text or text_ms except through fdv_text_copy (tests/
test_fdv_text.c tests the copy itself). Exit 1 on a failed check."""
import re
import sys
from pathlib import Path

root = Path(__file__).resolve().parent.parent / "src"
checks = failed = 0


def ok(c, what):
    global checks, failed
    checks += 1
    if not c:
        failed += 1
        print("FAIL: " + what)


def strip_comments(s):
    s = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), s, flags=re.S)
    return re.sub(r"//[^\n]*", "", s)


w = strip_comments((root / "modes/fdv.c").read_text(errors="replace"))
m = re.search(r"static void on_text\([^)]*\)\s*\{(.*?)\n\}", w, flags=re.S)
ok(m is not None, "modes/fdv.c on_text found")
if m:
    body = m.group(1)
    seq = [x.start() for x in re.finditer(r"fdv_status\.text_seq\+\+", body)]
    wr = [x.start() for x in re.finditer(r"fdv_status\.text(_ms)?\s*(\[[^\]]*\])?\s*=", body)]
    ok(len(seq) == 2, "on_text: text_seq stepped twice (odd while writing, even after)")
    ok(wr and len(seq) == 2 and seq[0] < min(wr) and max(wr) < seq[1],
       "on_text: every write of text and text_ms between the two steps")
readers = 0
for p in sorted(root.rglob("*.c")):
    rel = p.relative_to(root).as_posix()
    if rel in ("modes/fdv.c",) or rel.startswith(("tests/", "third_party/")):
        continue
    s = strip_comments(p.read_text(errors="replace"))
    if "fdv_status" not in s:
        continue
    for x in re.finditer(r"fdv_status\.(text_ms|text)\b", s):
        line = s.count("\n", 0, x.start()) + 1
        ok(False, "%s:%d reads fdv_status.%s itself, not through fdv_text_copy" % (rel, line, x.group(1)))
    if "fdv_text_copy" in s:
        readers += 1
ok(readers >= 3, "the readers (call_ui.c, voc_cmd.c, fdv_app.c) use fdv_text_copy (%d do)" % readers)

print("test_fdv_text_readers: %d checks, %d failed" % (checks, failed))
sys.exit(1 if failed else 0)
