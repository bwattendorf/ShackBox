#!/usr/bin/env python3
"""hotspot_open (src/app/hotspot.c) after a task start that failed (#107,
2026-12-23 review): the voc task's hooks into the lent memory (dv_call_tap,
dv_feed_hotspot, hs_net_hooks, voc_tick_hook) stay set, and the voc task
may be inside rf_tap or the feed, so a second hotspot_open must not zero
or re-init that memory under it. hotspot.c has no host build (FreeRTOS,
the Wi-Fi task, the card), so this reads the source: in hotspot_open the
memset of lent, the inits of the parts the voc task reads and the hook
assignments sit in one block guarded by the hooks not being set yet, and
no hook is ever set back to 0 (the voc task reads each twice: check, then
call). Exit 1 on a failed check."""
import re
import sys
from pathlib import Path

src = (Path(__file__).resolve().parent.parent / "src" / "app" / "hotspot.c").read_text(errors="replace")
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


def block_at(s, i):
    """from the '{' at or after @i to its match"""
    i = s.index("{", i)
    depth = 0
    for j in range(i, len(s)):
        depth += {"{": 1, "}": -1}.get(s[j], 0)
        if depth == 0:
            return s[i:j + 1]
    return ""


s = strip_comments(src)
m = re.search(r"^void hotspot_open\(void\)\s*\{", s, flags=re.M)
ok(m is not None, "hotspot_open found")
if m:
    fn = block_at(s, m.end() - 1)
    g = re.search(r"if\s*\(\s*dv_call_tap\s*!=\s*rf_tap\s*\)\s*\{", fn)
    ok(g is not None, "hotspot_open: lent made only while the hooks are not set (dv_call_tap != rf_tap)")
    guarded = block_at(fn, g.end() - 1) if g else ""
    rest = fn.replace(guarded, "") if guarded else fn
    for what in (r"memset\s*\(\s*lent\b", r"hs_rf_ring_init\s*\(", r"hs_air_init\s*\(", r"hs_xtap_init\s*\(",
                 r"hs_xair_init\s*\(", r"hs_relay_init\s*\(", r"\bdv_call_tap\s*=", r"\bdv_feed_hotspot\s*=",
                 r"\bhs_net_hooks\s*=", r"\bvoc_tick_hook\s*="):
        ok(re.search(what, guarded) is not None, "hotspot_open: %s inside the guarded block" % what)
        ok(re.search(what, rest) is None, "hotspot_open: no %s outside it" % what)
for hook in ("dv_call_tap", "dv_feed_hotspot", "hs_net_hooks", "voc_tick_hook"):
    ok(re.search(r"\b" + hook + r"\s*=\s*(0|NULL)\s*;", s) is None, "hotspot.c never sets %s back to 0" % hook)

print("test_hotspot_open: %d checks, %d failed" % (checks, failed))
sys.exit(1 if failed else 0)
