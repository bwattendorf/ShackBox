#!/usr/bin/env python3
"""No real device's hardware address in the tree (the repo is public):
every MAC or Bluetooth address written in src/, docs/ and tools/ is one
of the made-up ones below, or a locally administered one (second hex
digit 2, 6, A or E), never one with a maker's OUI (a real radio's or
keyboard's address). Examples and fixtures use the made-up ones.

    python3 tools/test_device_ids.py"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MADE_UP = {"00:11:22:33:44:55", "aa:bb:cc:dd:ee:ff", "0a:0b:0c:0d:0e:0f", "00:00:00:00:00:00",
           "ff:ff:ff:ff:ff:ff"}
ADDR = re.compile(r"(?<![0-9A-Fa-f:])((?:[0-9A-Fa-f]{2}:){5}[0-9A-Fa-f]{2})(?![0-9A-Fa-f:])")
checks = failed = 0

for top in ("src", "docs", "tools"):
    for p in sorted((ROOT / top).rglob("*")):
        if not p.is_file() or "third_party" in p.parts or "build" in p.parts:
            continue
        if p.suffix.lower() not in (".c", ".h", ".md", ".py", ".html", ".js", ".txt", ".s"):
            continue
        for n, line in enumerate(p.read_text(errors="replace").splitlines(), 1):
            for a in ADDR.findall(line):
                checks += 1
                a = a.lower()
                if a not in MADE_UP and a[1] not in "26ae":
                    failed += 1
                    print("failed: %s:%d: a real-looking hardware address (use 00:11:22:33:44:55)"
                          % (p.relative_to(ROOT), n))
checks += 1
print("test_device_ids  %d checks, %d failed" % (checks, failed))
sys.exit(1 if failed else 0)
