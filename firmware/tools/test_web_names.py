#!/usr/bin/env python3
"""The radio's web pages (src/wifi/*.html) name ShackBox or the IC-705 in
their <title> and <h1>, never "Open705": the product is ShackBox since
2026-12-16 (docs/RENAME.md); Open705 is credited as upstream, and its FPGA
keeps its name on the radio's screen. Found 2026-12-23 on the radio: the
BBS page still said "Open705 BBS"."""
import pathlib
import re
import sys

HERE = pathlib.Path(__file__).resolve().parent
PAGES = sorted((HERE.parent / "src" / "wifi").glob("*.html"))
checks = failed = 0


def check(ok, what):
    global checks, failed
    checks += 1
    if not ok:
        failed += 1
        print("FAIL", what)


check(len(PAGES) >= 4, f"the web pages found: {len(PAGES)}")
for page in PAGES:
    text = page.read_text(encoding="utf-8", errors="replace")
    heads = re.findall(r"<(title|h1)[^>]*>(.*?)</\1>", text, re.S | re.I)
    check(bool(heads), f"{page.name}: a <title> or <h1>")
    for tag, words in heads:
        check("open705" not in words.lower(), f"{page.name}: <{tag}> says {words.strip()!r}")
print(f"test_web_names: {checks} checks, {failed} failed")
sys.exit(1 if failed else 0)
