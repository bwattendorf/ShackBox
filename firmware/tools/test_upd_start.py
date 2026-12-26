#!/usr/bin/env python3
"""The online update's start-up wiring (src/app/main.c): a cut update is
mended at each start before anything uses the card's program files.

  - card_ready() calls upd_run_start() once, right after sdp_start() (the
    folders made) and before anything else in it that reads or writes the
    card (the moves, the settings, the logs, the apps' list);
  - card_poll() calls upd_run_poll() (the page's jobs, in the remote task
    that owns the card), and no interrupt handler calls either;
  - the trial of a new version (app/upd_run.h): both ways the program ends
    as it should, app_switch_off() and app_leaving(), call
    upd_run_leaving() once, before the log's last write; card_poll() calls
    upd_run_confirm_tick(); the screen's and the radio's tasks each say
    they run, once, from their own loop;
  - rtos/remote_task.c: a restart asked for while transmitting waits for
    the end of it, and is not forgotten.

    python3 tools/test_upd_start.py [main.c]

Prints "test_upd_start: N checks, M failed" (make test adds it up).
"""
import re
import sys
from pathlib import Path

REMOTE = Path(__file__).resolve().parent.parent / "src" / "rtos" / "remote_task.c"
MAIN = Path(__file__).resolve().parent.parent / "src" / "app" / "main.c"
checks = failed = 0


def check(ok, what):
    global checks, failed
    checks += 1
    if not ok:
        failed += 1
        print(f"test_upd_start: FAILED: {what}")


def body(src, name, args="void"):
    m = re.search(r"\n(?:static\s+)?void\s+" + name + r"\s*\(" + args + r"\)\s*\{", src)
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
    check("upd_run_confirm_tick" in poll, "card_poll calls upd_run_confirm_tick")
    for name in ("app_switch_off", "app_leaving"):
        end = calls(body(src, name))
        check(end.count("upd_run_leaving") == 1, f"{name} calls upd_run_leaving once")
        check("upd_run_leaving" in end and "log_card_save_all" in end and
              end.index("upd_run_leaving") < end.index("log_card_save_all"),
              f"{name}: upd_run_leaving before the log's last write")
    for task, who in (("gui_task", "SCREEN"), ("dsp_task", "RADIO")):
        code = body(src, task, r"void\s*\*\s*\w+")
        sign = f"upd_run_alive(UPD_ALIVE_{who})"
        check(src.count(sign) == 1 and code.count(sign) == 1, f"{task} alone calls {sign}")
        loop = re.search(r"for \(;;\)|while \(1\)", code)
        check(bool(loop) and sign in code and code.index(sign) > loop.start(), f"{task}: {sign} in its loop")
    for isr in re.findall(r"\n(?:static\s+)?void\s+(\w*(?:irq|isr|IRQ|ISR)\w*)\s*\(", src):
        check(not {"upd_run_start", "upd_run_poll"} & set(calls(body(src, isr))), f"{isr} calls no update")
    task = body(REMOTE.read_text(), "remote_task", r"void\s*\*\s*\w+")
    check(bool(re.search(r"if \(restart_asked && !remote_tx_busy\(\)\) \{\s*restart_asked = 0;\s*cmd_restart\(", task)),
          "remote_task: restart_asked is cleared only when not transmitting")
    # a restart that could not be done: an online update's hold on the
    # transmitter ends (the job left it on for the restart)
    check(bool(re.search(r"cmd_restart\(0, 0\);\s*tx_guard_card_work\(0\);", re.sub(r"/\*.*?\*/", "", task, flags=re.S))),
          "remote_task: back from a restart, key-ups go on")
    print(f"test_upd_start: {checks} checks, {failed} failed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
