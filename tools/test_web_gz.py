#!/usr/bin/env python3
"""tools/web_gz.py: the web pages packed the same way every build, each
unpacking to the page itself, and the image check refusing a page that is
cut, changed, missing or not gzip.

    python3 tools/test_web_gz.py [SRC]

Uses the pages in SRC/wifi (default src/ next to this folder). Prints
"test_web_gz.py: N checks, M failed" as the C tests do (src/Makefile).
"""
import gzip
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import web_gz  # noqa: E402

SRC = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[1] / "src"
checks = failed = 0


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAIL: " + what)


def image(parts):
    """an image from APP_BASE: (symbol, bytes) laid one after the other,
    with the symbols' addresses"""
    raw, syms = b"\0" * 64, {}
    for name, data in parts:
        syms[name] = web_gz.APP_BASE + len(raw)
        raw += data
        syms[name + "_end"] = web_gz.APP_BASE + len(raw)
        raw += b"\0" * 3
    return raw, syms


def test_pages():
    pages = sorted((SRC / "wifi").glob("*.html"))
    ok(len(pages) >= 3, f"the pages in {SRC / 'wifi'}: {[p.name for p in pages]}")
    for p in pages:
        page = p.read_bytes()
        gz = web_gz.pack(page)
        ok(gzip.decompress(gz) == page, p.name + " unpacks to itself")
        ok(web_gz.pack(page) == gz, p.name + " packs to the same bytes twice")
        ok(gz[:3] == b"\x1f\x8b\x08" and gz[4:8] == b"\0\0\0\0" and not gz[3] & 0x08,
           p.name + ": gzip, deflate, time 0, no file name")
        ok(len(gz) < len(page), f"{p.name}: {len(page)} -> {len(gz)} bytes")


def test_check():
    a, b = b"<html>a page</html>\n" * 50, "<html>another</html>\n".encode() * 20
    raw, syms = image([("web_page", web_gz.pack(a)), ("bbs_page", web_gz.pack(b))])
    pages = {"web_page": a, "bbs_page": b}
    ok(web_gz.check(raw, syms, pages) == [], "both pages served whole")

    ok(web_gz.check(raw, syms, {"web_page": a + b"x"}) == ["web_page"], "a page changed since")
    cut = dict(syms, web_page_end=syms["web_page_end"] - 1)
    bad = web_gz.check(raw, cut, pages)
    ok(len(bad) == 1 and bad[0].startswith("web_page"), "the served bytes one short")
    flipped = bytearray(raw)
    flipped[syms["bbs_page"] - web_gz.APP_BASE + 20] ^= 1
    bad = web_gz.check(bytes(flipped), syms, pages)
    ok(len(bad) == 1 and bad[0].startswith("bbs_page"), "one byte changed in the image")
    plain, psyms = image([("web_page", a)])
    ok(web_gz.check(plain, psyms, {"web_page": a}) == ["web_page"], "the page in plain, not gzip")
    missing = {k: v for k, v in syms.items() if k != "bbs_page_end"}
    bad = web_gz.check(raw, missing, pages)
    ok(len(bad) == 1 and bad[0].startswith("bbs_page"), "a page's end missing from the ELF")
    past = dict(syms, bbs_page_end=web_gz.APP_BASE + len(raw) + 4)
    bad = web_gz.check(raw, past, pages)
    ok(len(bad) == 1 and bad[0].startswith("bbs_page"), "a page past the image's end")


def elf(sections):
    """a 32-bit little-endian ELF with @sections (type, flags, addr, bytes)
    after a null section, laid out as ld does: contents, then the headers"""
    body, heads = b"", [bytes(40)]
    for kind, flags, addr, data in sections:
        off = 52 + len(body)
        heads.append(struct.pack("<IIIIIIIIII", 0, kind, flags, addr, off, len(data), 0, 0, 4, 0))
        body += data if kind == 1 else b""
    shoff = 52 + len(body)
    head = b"\x7fELF\x01\x01\x01" + bytes(9) + struct.pack("<HHIIIIIHHHHHH", 2, 40, 1, APP, 0, shoff,
                                                            0, 52, 0, 0, 40, len(heads), 0)
    return head + body + b"".join(heads)


APP = web_gz.APP_BASE


def test_elf():
    text, data = b"T" * 10, b"D" * 6
    img = web_gz.elf_image(elf([(1, 6, APP, text), (1, 3, APP + 16, data), (8, 3, APP + 64, bytes(100)),
                                (1, 0, 0, b"comment")]))
    ok(img == text + bytes(6) + data, "sections at their addresses, gaps zero, .bss and unloaded ones out")
    try:
        web_gz.elf_image(elf([(1, 2, APP - 16, text)]))
        ok(False, "a loaded section below APP.BIN's start refused")
    except ValueError:
        ok(True, "")
    try:
        web_gz.elf_image(b"MZ" + bytes(60))
        ok(False, "not an ELF refused")
    except ValueError:
        ok(True, "")
    a = b"<html>page</html>" * 9
    gz = web_gz.pack(a)
    img = web_gz.elf_image(elf([(1, 6, APP, b"x" * 8 + gz)]))
    syms = {"web_page": APP + 8, "web_page_end": APP + 8 + len(gz)}
    ok(web_gz.check(img, syms, {"web_page": a}) == [], "a page read back from an ELF")


test_pages()
test_check()
test_elf()
print(f"test_web_gz.py: {checks} checks, {failed} failed")
sys.exit(1 if failed else 0)
