#!/usr/bin/env python3
"""The start's order on the screen, as a test (Fix 2026-12-18, Bruce saw
the main screen, then the splash, then the main screen again).

    python3 tools/test_start_order.py [SRC]

Reads src/app/main.c and src/app/splash.c (SRC, default src/ next to this
folder); builds and runs nothing. In main.c's gui_task, before the LCD is
first lit (lcd_on):

  - the screen is held dark with splash_hold(splash_settled(), ...) (the
    3 s limit is splash.h's, tested by src/tests/test_splash.c);
  - splash_poll() puts the picture, if read, over the first frame before
    that frame is drawn (lv_refr_now) and lit;

and in splash.c, splash_load marks itself finished (settled = 1) after
its work on every path: its whole body is load(); settled = 1;.

Also checks that these checks find what they should on altered copies.

Prints "test_start_order: N checks, M failed" as the C tests do.
"""
import re
import sys
from pathlib import Path

checks = failed = 0


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAIL: " + what)


def no_comments(src):
    src = re.sub(r"/\*.*?\*/", lambda m: re.sub(r"[^\n]", " ", m.group(0)), src, flags=re.S)
    return re.sub(r"//[^\n]*", "", src)


def body(src, head):
    """the body of the function whose definition starts with @head, or None"""
    i = src.find(head)
    if i < 0:
        return None
    i = src.find("{", i)
    depth = 0
    for j in range(i, len(src)):
        if src[j] == "{":
            depth += 1
        elif src[j] == "}":
            depth -= 1
            if depth == 0:
                return src[i + 1:j]
    return None


def gui_problems(main_c):
    """what is wrong with gui_task's start: a list of words, empty if right"""
    b = body(no_comments(main_c), "static void gui_task(")
    if b is None:
        return ["no gui_task"]
    out = []
    lit = b.find("lcd_on(")
    hold = b.find("splash_hold(")
    poll = b.find("splash_poll(")
    draw = b.find("lv_refr_now(")
    if lit < 0:
        out.append("gui_task never lights the LCD")
    if hold < 0 or (lit >= 0 and hold > lit):
        out.append("the screen is lit before splash_hold has waited for the start screen")
    elif "splash_settled()" not in b[hold:lit]:
        out.append("splash_hold is not asked with splash_settled()")
    if poll < 0 or (lit >= 0 and poll > lit):
        out.append("splash_poll is not called before the LCD is lit")
    elif hold >= 0 and poll < hold:
        out.append("splash_poll is called before the wait for the start screen")
    if draw < 0 or (poll >= 0 and draw < poll) or (lit >= 0 and draw > lit):
        out.append("the first frame is not drawn between splash_poll and lcd_on")
    return out


def splash_problems(splash_c):
    b = body(no_comments(splash_c), "void splash_load(void)")
    if b is None:
        return ["no splash_load"]
    if re.sub(r"\s+", " ", b).strip() != "load(); settled = 1;":
        return ["splash_load is not load(); settled = 1;"]
    if body(no_comments(splash_c), "int splash_settled(void)") is None:
        return ["no splash_settled"]
    return []


def main():
    src = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parent.parent / "src"
    main_c = (src / "app" / "main.c").read_text()
    splash_c = (src / "app" / "splash.c").read_text()

    p = gui_problems(main_c)
    ok(not p, "main.c gui_task: " + "; ".join(p))
    p = splash_problems(splash_c)
    ok(not p, "splash.c: " + "; ".join(p))

    # the checks themselves, on altered copies
    b = body(main_c, "static void gui_task(")
    ok(b is not None and "lcd_on(" in b, "gui_task found with its lcd_on")
    if b is not None:
        lit_first = b.replace("lcd_on(", "lcd_on_moved(", 1)
        lit_first = lit_first.replace("splash_hold(", "lcd_on((const void *)FB);\n        splash_hold(", 1)
        ok(gui_problems(main_c.replace(b, lit_first)), "the LCD lit before the wait is found")
        no_poll = b.replace("splash_poll();", "", 1)
        ok(gui_problems(main_c.replace(b, no_poll)), "splash_poll missing before lcd_on is found")
        no_wait = b.replace("splash_hold(", "never_hold(", 1)
        ok(gui_problems(main_c.replace(b, no_wait)), "no wait is found")
    early = splash_c.replace("load();\n    settled = 1;", "settled = 1;\n    load();", 1)
    ok(early != splash_c and splash_problems(early), "settled before the load is found")

    print("test_start_order: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
