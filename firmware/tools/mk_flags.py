#!/usr/bin/env python3
"""app/flags_tab.c: small flags for the countries of app/prefix_tab.c.

  python3 tools/mk_flags.py DIR     (from firmware/)

DIR holds flagcdn.com's 16x12.zip unpacked (us.png, gb-sct.png, ...).
Flagpedia: "Flag images are in the public domain (exempt from copyright).
They are completely free for non-commercial and even commercial use."
(https://flagpedia.net/about, read 2026-12-28.) Needs Pillow. Each flag is
brought down to 16 colours, two pixels a byte.
"""
import re
import sys
from pathlib import Path

from PIL import Image

W, H = 16, 12
SRC = Path(__file__).resolve().parent.parent / "src"
# places of prefix_tab.c that are part of a country (its own flag there)
PART = {"AK": "us", "HI": "us", "IC": "es", "BAL": "es", "MAD": "pt", "AZO": "pt", "SAR": "it", "SIC": "it",
        "NL1": "ca", "NL2": "ca", "YT": "ca", "PEI": "ca"}
# DXCC entities within the United Kingdom's prefixes: number, flag, name
UK = [(223, "gb-eng", "England"), (279, "gb-sct", "Scotland"), (294, "gb-wls", "Wales"),
      (265, "gb", "Northern Ireland"), (114, "im", "Isle of Man"), (106, "gg", "Guernsey"), (122, "je", "Jersey")]


def flag(path):
    im = Image.open(path).convert("RGBA")
    if im.size != (W, H):
        sys.exit("%s is %dx%d" % (path, *im.size))
    back = Image.new("RGBA", im.size, (24, 32, 44, 255))    # Nepal's is not a rectangle
    im = Image.alpha_composite(back, im).convert("RGB").quantize(16, method=Image.Quantize.MEDIANCUT, dither=0)
    pal = (im.getpalette() + [0] * 48)[:48]
    px = list(im.getdata())
    return ([(pal[i] >> 3) << 11 | (pal[i + 1] >> 2) << 5 | pal[i + 2] >> 3 for i in range(0, 48, 3)],
            [px[i] | px[i + 1] << 4 for i in range(0, W * H, 2)])


def main():
    d = Path(sys.argv[1])
    tab = (SRC / "app/prefix_tab.c").read_text()
    places = re.findall(r"\},\s*/\* ([A-Z0-9]+)(?: \d)? \*/", tab[tab.index("prefix_places["):])
    want = [PART.get(p, p.lower()) for p in places]
    codes = sorted(set(want) | {f for _, f, _ in UK} | {"us"})
    out = ["/* Made by tools/mk_flags.py from Flagpedia's public-domain flags: do not",
           " * edit. See flags.h and docs/PROVENANCE.md. */", '#include "flags.h"', "",
           "const int flag_n = %d, flag_n_places = %d, flag_us = %d;" % (len(codes), len(places), codes.index("us")),
           "", "/* by place (prefix_tab.c) */", "const uint8_t flag_of_place[%d] = {" % len(places)]
    nums = [str(codes.index(w)) for w in want]
    out += ["    " + ", ".join(nums[i:i + 20]) + "," for i in range(0, len(nums), 20)] + ["};", ""]
    out += ["const struct flag_uk flag_uk[] = {"]
    out += ['    { %d, %d, "%s" },' % (n, codes.index(f), name) for n, f, name in UK] + ["};",
            "const int flag_n_uk = %d;" % len(UK), "", "const struct flag flags[%d] = {" % len(codes)]
    for c in codes:
        pal, px = flag(d / (c + ".png"))
        out += ["    { { " + ", ".join("0x%04X" % p for p in pal) + " },     /* %s */" % c]
        rows = [", ".join("0x%02X" % b for b in px[i:i + 24]) for i in range(0, len(px), 24)]
        out += ["      { " + rows[0] + ","] + ["        " + r + "," for r in rows[1:]]
        out[-1] = out[-1][:-1] + " } },"
    (SRC / "app/flags_tab.c").write_text("\n".join(out + ["};", ""]))
    print("%d places, %d flags, %d bytes" % (len(places), len(codes), len(codes) * 128 + len(places)))


main()
