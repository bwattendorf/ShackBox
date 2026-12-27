#!/usr/bin/env python3
"""The Wi-Fi task's settings copies (src/wifi/wifi.c; #107, 2026-12-23
review): a struct settings holds the hotspot's network password and the
other secrets, about 876 bytes. wifi.c has no host build (the NWP, FreeRTOS),
so this reads the source: in wifi.c every struct settings is static (off
the Wi-Fi task's 8 KB stack, which the heard fetch's buffers share), and
every settings_get(&X) there is followed, in the same block, by a wipe of
X (memset(&X, 0, sizeof X)) and a compiler barrier on it, so no copy of a
password stays in RAM after it is read. Since ramfree (2026-12-23) the
heard planner, the only reader there, takes two fields through
heard_run_settings (app/heard_run.c) and no struct settings at all: then
that function must copy only ft8_call and heard, so no password is copied
in the first place. Exit 1 on a failed check."""
import re
import sys
from pathlib import Path

src = (Path(__file__).resolve().parent.parent / "src" / "wifi" / "wifi.c").read_text(errors="replace")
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


def enclosing_block(s, i):
    """the text of the innermost {...} holding position @i"""
    depth = 0
    for j in range(i, -1, -1):
        if s[j] == "}":
            depth += 1
        elif s[j] == "{":
            if depth == 0:
                start = j
                break
            depth -= 1
    else:
        return ""
    depth = 0
    for k in range(start, len(s)):
        depth += {"{": 1, "}": -1}.get(s[k], 0)
        if depth == 0:
            return s[start:k + 1]
    return ""


s = strip_comments(src)
decls = list(re.finditer(r"^[ \t]*(static[ \t]+)?struct[ \t]+settings[ \t]+(\w+)[ \t]*;", s, flags=re.M))
gets = list(re.finditer(r"settings_get\s*\(\s*&\s*(\w+)\s*\)", s))
fields = re.search(r"heard_run_settings\s*\(\s*&\s*\w+\s*\)", s)
# Since rc1-04 the heard planner runs in the remote task (main.c) and wifi.c
# reads no setting at all: nothing to wipe there. heard_run_settings is held
# to its two fields wherever it is called from.
ok(gets or fields is not None or not re.search(r"\bstruct\s+settings\b|\bsettings_(get|read)\b|\bSETTINGS_FIELD\b", s),
   "wifi.c: reads settings in a way this check does not know")
if True:
    # the two fields only: heard_run_settings's body copies ft8_call and heard,
    # through SETTINGS_FIELD, and nothing else of the settings
    run = strip_comments((Path(__file__).resolve().parent.parent / "src" / "app" / "heard_run.c")
                         .read_text(errors="replace"))
    m = re.search(r"void\s+heard_run_settings\s*\([^)]*\)\s*\{", run)
    body = enclosing_block(run, m.end()) if m else ""
    ok(m is not None, "heard_run.c defines heard_run_settings")
    copied = re.findall(r"SETTINGS_FIELD\s*\(\s*(\w+)\s*,", body)
    ok(sorted(copied) == ["ft8_call", "heard"],
       "heard_run_settings copies ft8_call and heard only (copies %s)" % copied)
    ok(re.search(r"settings_(get|read)\s*\(", body) is None,
       "heard_run_settings makes no other copy of the settings")
for d in decls:
    ok(d.group(1) is not None, "wifi.c: struct settings %s is static (off the Wi-Fi task's stack)" % d.group(2))
for g in gets:
    name = g.group(1)
    blk = enclosing_block(s, g.start())
    after = blk[blk.find(g.group(0)) + len(g.group(0)):] if blk else ""
    ok(re.search(r"memset\s*\(\s*&\s*" + name + r"\s*,\s*0\s*,\s*sizeof\s*\(?\s*" + name + r"\s*\)?\s*\)", after)
       is not None, "wifi.c: settings_get(&%s) followed by its wipe in the same block" % name)
    ok(re.search(r"__asm__\s+volatile\s*\([^;]*&\s*" + name + r"[^;]*\"memory\"", after) is not None,
       "wifi.c: the wipe of %s kept (a barrier on it after the memset)" % name)

print("test_wifi_settings_wipe: %d checks, %d failed" % (checks, failed))
sys.exit(1 if failed else 0)
