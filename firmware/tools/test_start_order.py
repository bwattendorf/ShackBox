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

And the radio's rails (PWRS) before the DSP reads its image flash (Fix
2026-12-19, a COLD start read "Flash ID 00 00 00"): main() switches them
on (power_rails_on) before it makes the tasks, and dsp_start makes sure
of them, lets them settle (flash_settle_left) and reads the flash's ID
through flash_wait_id (src/tests/test_flash_wait.c) before the FPGA;
reads src/drivers/dsp.c too.

And the V/UHF LO's init against the sub-CPU's reset in lcd_on() (Fix
2026-12-19): asked again, with the frequency, after a reset that came
after it (reads src/drivers/radio.c).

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
    told = b.find("splash_lit(")
    if told < 0 or (lit >= 0 and told < lit):
        out.append("splash_lit() is not called once the LCD is lit")
    elif b.find("splash_poll(", lit) >= 0 and b.find("splash_poll(", lit) < told:
        out.append("splash_poll runs between lcd_on and splash_lit")
    return out


def splash_problems(splash_c):
    b = body(no_comments(splash_c), "void splash_load(void)")
    if b is None:
        return ["no splash_load"]
    if re.sub(r"\s+", " ", b).strip() != "load(); settled = 1;":
        return ["splash_load is not load(); settled = 1;"]
    if body(no_comments(splash_c), "int splash_settled(void)") is None:
        return ["no splash_settled"]
    # Fix 2026-12-22: not again on the way back from an app (APP.BIN
    # started a second time, the radio not)
    ld = body(no_comments(splash_c), "static void load(void)")
    if ld is None:
        return ["no load"]
    back = ld.find("apps_back(")
    if back < 0 or (ld.find("sdp_find(") >= 0 and back > ld.find("sdp_find(")):
        return ["load reads the start screen on the way back from an app"]
    # Fix 2026-12-22: a picture read after the screen lit is dropped
    p = body(no_comments(splash_c), "void splash_poll(void)")
    if p is None:
        return ["no splash_poll"]
    late = p.find("splash_too_late(lit, canvas != 0)")
    make = p.find("lv_canvas_create(")
    if late < 0 or (make >= 0 and late > make):
        return ["splash_poll can show a picture read after the screen lit"]
    if "vPortFree(px)" not in p[late:make]:
        return ["splash_poll does not free a picture read too late"]
    return []


def rails_problems(main_c, dsp_c):
    """the radio's rails before the DSP reads its image flash (Fix
    2026-12-19: after a COLD start the flash read 00 00 00 and the DSP never
    started: PWRS came up only in lcd_on(), which since the start screen's
    wait is after the dsp task's start): a list of words, empty if right"""
    out = []
    m = body(no_comments(main_c), "int main(void)")
    if m is None:
        return ["no main"]
    rails = m.find("power_rails_on(")
    task = m.find("xTaskCreate(")
    if rails < 0:
        out.append("main never switches the rails on (power_rails_on)")
    elif task >= 0 and rails > task:
        out.append("main switches the rails on only after the tasks are made")
    d = body(no_comments(dsp_c), "int dsp_start(")
    if d is None:
        return out + ["no dsp_start"]
    rails = d.find("power_rails_on(")
    settle = d.find("flash_settle_left(")
    wait = d.find("flash_wait_id(")
    fpga = d.find("dsp_fpga_config(")
    if "dsp_flash(" in d:
        out.append("dsp_start reads the flash once, not through flash_wait_id")
    if rails < 0 or (wait >= 0 and rails > wait):
        out.append("dsp_start reads the flash before making sure of the rails")
    if settle < 0 or rails < 0 or settle < rails or (wait >= 0 and settle > wait):
        out.append("dsp_start does not let the rails settle between switching them on and the read")
    if wait < 0 or (fpga >= 0 and wait > fpga):
        out.append("dsp_start does not wait for the flash's ID before the FPGA")
    return out


def vuhf_problems(radio_c, main_c):
    """the V/UHF LO's init against a sub-CPU reset after it (Fix 2026-12-19:
    V/UHF dead after a start, HF fine). radio_init() (the dsp task) asks the
    sub-CPU for the LMX2571's init once the FPGA, the SHARC and REFV are up;
    lcd_on()'s sublink_start() (the gui task, after the start screen's
    wait) resets the sub-CPU, which undoes it. So sub_lmx_init notes the
    sub-CPU's reset count when it asks, and radio_sub_apply (the gui task,
    after lcd_on) asks again, with the frequency sent again, when the count
    has changed since; the gui task notes when the sub-CPU was started. A
    list of words, empty if right"""
    out = []
    r = no_comments(radio_c)
    init = body(r, "static void sub_lmx_init(void)\n{")
    again = body(r, "static void sub_lmx_again(")
    apply = body(r, "void radio_sub_apply(void)")
    if init is None or "lmx_resets = sublink_stats()->resets" not in init:
        out.append("sub_lmx_init does not note the sub-CPU's resets")
    elif init.find("lmx_resets =") > init.find("sub_lmx_again(") >= 0 or \
            ("sublink_radio_init(" in init and init.find("lmx_resets =") > init.find("sublink_radio_init(")):
        out.append("sub_lmx_init notes the resets after asking")
    if again is None or "sublink_radio_init(" not in again or "sub_sent = 0xFFFFFFFF" not in again:
        out.append("no sub_lmx_again asking for the init and the frequency again")
    if apply is None or "sublink_stats()->resets != lmx_resets" not in apply or "sub_lmx_again(" not in apply:
        out.append("radio_sub_apply does not ask again after a sub-CPU reset")
    elif apply.find("sub_lmx_again(") > apply.find("sublink_write(6"):
        out.append("radio_sub_apply sends the frequency before asking again")
    g = body(no_comments(main_c), "static void gui_task(")
    if g is None or "radio_note_sub_start(" not in g or g.find("radio_note_sub_start(") < g.find("lcd_on("):
        out.append("gui_task does not note the sub-CPU's start after lcd_on")
    return out


def main():
    src = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parent.parent / "src"
    main_c = (src / "app" / "main.c").read_text()
    splash_c = (src / "app" / "splash.c").read_text()

    p = gui_problems(main_c)
    ok(not p, "main.c gui_task: " + "; ".join(p))
    p = splash_problems(splash_c)
    ok(not p, "splash.c: " + "; ".join(p))
    dsp_c = (src / "drivers" / "dsp.c").read_text()
    p = rails_problems(main_c, dsp_c)
    ok(not p, "the rails before the flash: " + "; ".join(p))
    radio_c = (src / "drivers" / "radio.c").read_text()
    p = vuhf_problems(radio_c, main_c)
    ok(not p, "the V/UHF LO after a sub-CPU reset: " + "; ".join(p))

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
        no_lit = b.replace("splash_lit();", "", 1)
        ok(no_lit != b and gui_problems(main_c.replace(b, no_lit)), "splash_lit missing is found")
    ld = body(splash_c, "static void load(void)")
    ok(ld is not None and "apps_back(0)" in ld, "load found with its apps_back")
    if ld is not None:
        ok(splash_problems(splash_c.replace(ld, ld.replace("apps_back(0)", "0", 1))),
           "a start screen on the way back from an app is found")
    p = body(splash_c, "void splash_poll(void)")
    ok(p is not None and "splash_too_late(" in p, "splash_poll found with its splash_too_late")
    if p is not None:
        shows_late = p.replace("splash_too_late(lit, canvas != 0)", "0", 1)
        ok(splash_problems(splash_c.replace(p, shows_late)), "a late picture shown is found")
    early = splash_c.replace("load();\n    settled = 1;", "settled = 1;\n    load();", 1)
    ok(early != splash_c and splash_problems(early), "settled before the load is found")

    # the rails' checks, on altered copies
    m = body(main_c, "int main(void)")
    ok(m is not None and "power_rails_on(" in m, "main found with its power_rails_on")
    if m is not None and "power_rails_on(" in m:
        ok(rails_problems(main_c.replace("power_rails_on(", "power_rails_gone(", 1), dsp_c),
           "main without the rails is found")
    d = body(dsp_c, "int dsp_start(")
    ok(d is not None and "flash_wait_id(" in d, "dsp_start found with its flash_wait_id")
    if d is not None:
        once = d.replace("flash_wait_id(", "dsp_flash(", 1)
        ok(rails_problems(main_c, dsp_c.replace(d, once)), "a single flash read is found")
        no_rails = d.replace("power_rails_on(", "power_rails_gone(", 1)
        ok(rails_problems(main_c, dsp_c.replace(d, no_rails)), "dsp_start without the rails is found")
        no_settle = d.replace("flash_settle_left(", "flash_settle_gone(", 1)
        ok(rails_problems(main_c, dsp_c.replace(d, no_settle)), "no settling is found")

    # the V/UHF checks, on altered copies
    a = body(radio_c, "void radio_sub_apply(void)")
    ok(a is not None and "sub_lmx_again(" in a, "radio_sub_apply found with its sub_lmx_again")
    if a is not None and "sub_lmx_again(" in a:
        ok(vuhf_problems(radio_c.replace(a, a.replace("sub_lmx_again(", "sub_lmx_gone(")), main_c),
           "no asking again is found")
    i = body(radio_c, "static void sub_lmx_init(void)\n{")
    if i is not None and "lmx_resets =" in i:
        ok(vuhf_problems(radio_c.replace(i, i.replace("lmx_resets =", "lmx_other =")), main_c),
           "the resets not noted is found")
    ok(vuhf_problems(radio_c, main_c.replace("radio_note_sub_start(", "radio_note_gone(")),
       "the sub-CPU's start not noted is found")

    print("test_start_order: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
