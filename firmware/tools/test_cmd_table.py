#!/usr/bin/env python3
"""Every console command reaches the radio: the remote task's own commands
(src/rtos/remote_task.c, commands[]) and the program's (src/app/ui_cmd.c,
ui_commands[]) fit in its table (MAX_COMMANDS). remote_task_extend() keeps
only what fits, so a command past it is in help's source but unknown on the
radio; the simulator has no such limit, so only this check finds it.

    python3 tools/test_cmd_table.py [SRC]

Prints "test_cmd_table.py: N checks, M failed" as the C tests do.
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


def table(path, start):
    text = path.read_text(encoding="utf-8")
    i = text.index(start)
    body = text[i:text.index("\n};", i)]
    return re.findall(r'^\s*\{\s*"([A-Za-z0-9_]+)"', body, re.M), text


own, rt = table(SRC / "rtos" / "remote_task.c", "static const struct remote_command commands[]")
ui, _ = table(SRC / "app" / "ui_cmd.c", "const struct remote_command ui_commands[]")
m = re.search(r"#define MAX_COMMANDS\s+(\d+)", rt)
check(m is not None, "MAX_COMMANDS found in remote_task.c")
mx = int(m.group(1)) if m else 0
check(len(own) > 0 and len(ui) > 0, "both command tables read (%d own, %d program)" % (len(own), len(ui)))
room = mx - len(own)
for i, name in enumerate(ui):
    check(i < room, "console command %r fits (number %d of %d, room for %d)" % (name, i + 1, len(ui), room))
names = own + ui
check(len(names) == len(set(names)), "no command name twice")
print("test_cmd_table.py: %d checks, %d failed" % (checks, failed))
sys.exit(1 if failed else 0)
