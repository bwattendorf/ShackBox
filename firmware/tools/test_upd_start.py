#!/usr/bin/env python3
"""The online update's start-up wiring (src/app/main.c): a cut update is
mended at each start before anything uses the card's program files.

  - card_ready() calls upd_run_start() once, right after sdp_start() (the
    folders made) and before anything else in it that reads or writes the
    card (the moves, the settings, the logs, the apps' list);
  - card_poll() calls upd_run_poll() (the page's jobs, in the remote task
    that owns the card), and no interrupt handler calls either.

    python3 tools/test_upd_start.py [main.c]

Prints "test_upd_start: N checks, M failed" (make test adds it up).
"""
import re
import sys
from pathlib import Path

MAIN = Path(__file__).resolve().parent.parent / "src" / "app" / "main.c"
checks = failed = 0


def check(ok, what):
    global checks, failed
    checks += 1
    if not ok:
        failed += 1
        print(f"test_upd_start: FAILED: {what}")


def body(src, name):
    m = re.search(r"\n(?:static\s+)?void\s+" + name + r"\s*\(void\)\s*\{", src)
    if not m:
        return ""
    i, depth = m.end(), 1
    while depth and i < len(src):
        depth += {"{": 1, "}": -1}.get(src[i], 0)
        i += 1
    return src[m.end():i]


def calls(code):
    code = re.sub(r"/\*.*?\*/", "", code, flags=re.S)
    return re.findall(r"\b([a-z_][a-z0-9_]*)\s*\(", code)


def main():
    path = Path(sys.argv[1]) if len(sys.argv) > 1 else MAIN
    src = path.read_text()
    ready = calls(body(src, "card_ready"))
    check(ready.count("upd_run_start") == 1, "card_ready calls upd_run_start once")
    if "sdp_start" in ready and "upd_run_start" in ready:
        i, j = ready.index("sdp_start"), ready.index("upd_run_start")
        check(j == i + 1, f"upd_run_start comes right after sdp_start (after it: {ready[i + 1:j]})")
    else:
        check(False, "card_ready calls sdp_start then upd_run_start")
    poll = calls(body(src, "card_poll"))
    check("upd_run_poll" in poll, "card_poll calls upd_run_poll")
    for isr in re.findall(r"\n(?:static\s+)?void\s+(\w*(?:irq|isr|IRQ|ISR)\w*)\s*\(", src):
        check(not {"upd_run_start", "upd_run_poll"} & set(calls(body(src, isr))), f"{isr} calls no update")
    print(f"test_upd_start: {checks} checks, {failed} failed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
