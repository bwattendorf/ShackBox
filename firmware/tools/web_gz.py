#!/usr/bin/env python3
"""The web pages in APP.BIN gzip-compressed (src/wifi/web.c serves them
with "Content-Encoding: gzip"): made at build time, checked in the image.

    web_gz.py pack PAGE.html OUT.gz
        gzip -9 of the page, the header's time 0 and no name (the same
        bytes every build); unpacked again and compared before it is kept
    web_gz.py check NM APP.elf SYMBOL=PAGE.html ...
        the bytes APP.BIN serves, SYMBOL[] .. SYMBOL_end[] read from the
        ELF's loaded sections as objcopy -O binary lays them out (the link
        checks this before APP.raw is made), unpacked and compared with
        each page: the build fails if one differs
"""
import gzip
import struct
import subprocess
import sys

APP_BASE = 0x20100000                   # where APP.BIN starts (src/rtos/app.ld)


def pack(page):
    """@page (bytes) gzip-compressed, the same bytes for the same page"""
    gz = gzip.compress(page, compresslevel=9, mtime=0)
    if gzip.decompress(gz) != page:
        raise ValueError("gzip did not give the page back")
    return gz


def served(raw, start, end):
    """the bytes from @start to @end (addresses) in the image @raw"""
    if not APP_BASE <= start <= end <= APP_BASE + len(raw):
        raise ValueError(f"{start:#x}..{end:#x} is not in the image")
    return raw[start - APP_BASE:end - APP_BASE]


def check(raw, syms, pages):
    """the pages (symbol: html bytes) that the image does not serve whole"""
    bad = []
    for name, page in pages.items():
        try:
            gz = served(raw, syms[name], syms[name + "_end"])
            ok = gz[:2] == b"\x1f\x8b" and gzip.decompress(gz) == page
        except (KeyError, ValueError, OSError, EOFError) as e:
            ok = False
            name = f"{name} ({e})"
        if not ok:
            bad.append(name)
    return bad


def elf_image(data):
    """the loaded bytes of a 32-bit little-endian ELF @data from APP_BASE,
    as objcopy -O binary gives them: each allocated section with contents
    (PROGBITS) at its address, gaps zero, the rest (.bss, NOBITS) left out"""
    if data[:6] != b"\x7fELF\x01\x01":
        raise ValueError("not a 32-bit little-endian ELF")
    shoff, = struct.unpack_from("<I", data, 0x20)
    shentsize, shnum = struct.unpack_from("<HH", data, 0x2E)
    image = bytearray()
    for i in range(shnum):
        _, kind, flags, addr, off, size = struct.unpack_from("<IIIIII", data, shoff + i * shentsize)
        if kind != 1 or not flags & 2 or not size:
            continue
        if addr < APP_BASE:
            raise ValueError(f"a section at {addr:#x}, below {APP_BASE:#x}")
        at = addr - APP_BASE
        if len(image) < at + size:
            image.extend(bytes(at + size - len(image)))
        image[at:at + size] = data[off:off + size]
    return bytes(image)


def symbols(nm, elf):
    out = subprocess.run([nm, elf], check=True, capture_output=True, text=True).stdout
    found = {}
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 3:
            found[parts[2]] = int(parts[0], 16)
    return found


def main():
    a = sys.argv[1:]
    if len(a) == 3 and a[0] == "pack":
        with open(a[1], "rb") as f:
            gz = pack(f.read())
        with open(a[2], "wb") as f:
            f.write(gz)
    elif len(a) >= 4 and a[0] == "check":
        nm, elf = a[1:3]
        pages = {}
        for item in a[3:]:
            name, _, html = item.partition("=")
            with open(html, "rb") as f:
                pages[name] = f.read()
        with open(elf, "rb") as f:
            raw = elf_image(f.read())
        bad = check(raw, symbols(nm, elf), pages)
        total = sum(len(p) for p in pages.values())
        print(f"web pages: {len(pages)} served gzip-compressed and checked, {total} bytes unpacked")
        if bad:
            sys.exit("web_gz: APP.BIN does not serve these pages whole: " + ", ".join(bad))
    else:
        sys.exit(__doc__.strip())


if __name__ == "__main__":
    main()
