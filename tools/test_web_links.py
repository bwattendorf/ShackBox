#!/usr/bin/env python3
"""The radio's web pages, every one reachable: each page wifi/web.c serves
(a path whose answer is reply_gz_page(.., NAME_page, ..)) is linked from the
main page (wifi/web_page.html), every link of the main page goes to a path
web.c serves, and each page is named in a document (docs/*.md).

    python3 tools/test_web_links.py [SRC]

Reads SRC/wifi (default src/ next to this folder). Prints
"test_web_links.py: N checks, M failed" as the C tests do (src/Makefile).
"""
import re
import sys
from pathlib import Path

SRC = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[1] / "src"
DOCS = SRC.parent / "docs"
checks = failed = 0


def check(ok, what):
    global checks, failed
    checks += 1
    if not ok:
        failed += 1
        print("FAIL: " + what)


def page_routes(web_c):
    """{path: page symbol} for every path whose block sends a packed page"""
    routes, served = {}, set()
    pending = []
    for line in web_c.splitlines():
        paths = re.findall(r'strcmp\(path, "(/[^"]*)"\)', line)
        served.update(paths)
        if re.search(r'if \(!strcmp\(path, "/', line):
            pending = paths
        m = re.search(r'reply_gz_page\(c, (\w+)_page,', line)
        if m and pending:
            for p in pending:
                routes[p] = m.group(1)
            pending = []
    return routes, served


def main():
    web_c = (SRC / "wifi" / "web.c").read_text(encoding="utf-8")
    main_page = (SRC / "wifi" / "web_page.html").read_text(encoding="utf-8")
    routes, served = page_routes(web_c)
    check(routes.get("/") == "web", "web.c serves the main page at /")
    check(len(routes) >= 2, "web.c's page routes found (%s)" % sorted(routes))
    links = set(re.findall(r'href="(/[^"#?]*)', main_page))
    docs = "\n".join(p.read_text(encoding="utf-8", errors="replace") for p in sorted(DOCS.glob("*.md")))
    pages = {}
    for path, sym in routes.items():                 # one path a page, the shortest (/hamclock, not /hamclock.html)
        if sym != "web" and (sym not in pages or len(path) < len(pages[sym])):
            pages[sym] = path
    for sym, path in sorted(pages.items()):
        check(path in links, "%s (wifi/%s_page.html) is linked from the main page (wifi/web_page.html)" % (path, sym))
        check(re.search(r"%s(?![\w/.-])" % re.escape(path), docs) is not None,
              "%s is named in a document (docs/*.md)" % path)
    for href in sorted(links):
        check(href in served, "the main page's link %s is a path web.c serves" % href)
    print("test_web_links.py: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
