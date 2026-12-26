#!/usr/bin/env python3
"""Make src/app/dxcc_tab.c: call sign prefixes to DXCC entities.

    python3 tools/mkdxcc.py CTY.CSV [-o src/app/dxcc_tab.c]

CTY.CSV is the Country Files' cty.csv (https://www.country-files.com/cty/cty.csv,
Copyright (c) 1994- AD1C, MIT licence: the notice goes into the made file and
into THIRD_PARTY_NOTICES.txt). It is not in this repository; the made file is.

What is taken: the prefixes, each with its entity, CQ zone and continent. Not
taken: its whole call signs (they are people's stations, and change every
week). What they say is kept in one bit: a prefix that has a station of
ANOTHER entity among them does not tell the entity surely (DXCC_LIKELY), nor
does the prefix of a series that is divided by the call only ("3D2/c", Conway
Reef). Left out of that are the large home countries of MAIN, where such a
station is one in thousands. The USA's own calls are of any zone 3 to 5 and
stay when their holder moves; its island prefixes (KH6, KL, KP4
...), which people on the mainland hold too, are DXCC_US.

ITU zones are left out: no award here counts them, and they double the table.
A prefix that says what a shorter one says already is left out as well.
"""
import argparse
import collections
import re
import sys
import zlib

DIGITS = " 0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ"        # the order dxcc.c packs in
KEY = 6                                                 # 37^6 < 2^32
CONT = ["NA", "SA", "EU", "AF", "OC", "AS", "AN"]
# USA, Canada, England, Italy, European and Asiatic Russia, Greece, France,
# Sweden, Spain, Australia, Japan, Poland, Norway: a call of theirs is taken
# for theirs although a few stations are elsewhere
MAIN = {291, 1, 223, 248, 54, 15, 236, 227, 284, 281, 150, 339, 269, 266}
# series of a MAIN country, and one more, whose stations are often elsewhere:
# France's overseas ones, the UK's events, Italy's special calls of area 0
# (Lazio's or Sardinia's), Antarctic bases, Japan's two island groups
ELSEWHERE = "TO TX FT GB II0 IO0 IP0 IQ0 IR0 KC4AA KC4US HF0 JD1".split()
NONE = ["4U"]                                           # the UN's: each station another entity
# Entities in more than one CQ zone, which the file gives one zone (its others
# are by call): no zone, but for the call areas that lie in one (the WAZ map).
# European Russia and Italy have their exceptions in the file.
MANY = {291, 1, 150, 15, 318, 13}
AREA = {"VO1": 5, "VO2": 2, "VY0": 0, "VY1": 1, "VY2": 5}
for _p in ("VA", "VE"):                                 # VE2 is in 2 and 5, VY0 in 1 and 2
    AREA.update({_p + d: z for d, z in zip("13456789", (5, 4, 4, 4, 4, 3, 1, 5))})
AREA.update({"VK" + d: 29 if d in "68" else 30 for d in "12345678"})
LIKELY, US = 0x10, 0x20


def read(path):
    """cty.csv: [(primary prefix, entity)], {prefix: (dxcc, cq, cont)}, {call: the same}"""
    ents, keys, calls = [], {}, {}
    with open(path, encoding="latin-1") as f:
        for line in f:
            line = line.strip()
            if not line:
                continue
            c = line.rstrip(";").split(",", 9)
            ents.append((c[0], int(c[2])))
            for t in c[9].split():
                m = re.match(r"(=?)([A-Z0-9/]+)(.*)$", t)
                if not m:
                    sys.exit("not a prefix: %r" % t)
                cq = re.search(r"\((\d+)\)", m[3])
                cont = re.search(r"\{(\w\w)\}", m[3])
                v = (int(c[2]), int(cq[1]) if cq else int(c[4]), cont[1] if cont else c[3])
                (calls if m[1] else keys).setdefault(m[2], v)
    return ents, keys, calls


def longest(call, d):
    for n in range(min(len(call), KEY), 0, -1):
        if call[:n] in d:
            return call[:n]
    return None


def pack(k):
    n = 0
    for c in k.ljust(KEY):
        n = n * 37 + DIGITS.index(c)
    return n


def table(path):
    ents, keys, calls = read(path)
    if len(ents) < 300 or len(keys) < 4000:
        sys.exit("%s: not the whole file (%d entities, %d prefixes)" % (path, len(ents), len(keys)))
    likely = set()
    for call, v in calls.items():
        k = None if "/" in call else longest(call, keys)
        if k and keys[k][0] != v[0] and keys[k][0] not in MAIN:
            likely.add(k)
    for p, _ in ents:                   # "3D2/c": the series 3D2 is divided by the call
        base = p.lstrip("*").split("/")[0]
        if "/" in p and not p.startswith("*") and base in keys and keys[base][0] not in MAIN:
            likely.add(base)
    for k in list(AREA) + ELSEWHERE + ["VE0"]:          # (VE0: Canada's ships)
        keys.setdefault(k, keys[longest(k, keys)])
        if k not in AREA:
            likely.add(k)
    val = {}
    for k, (dxcc, cq, cont) in keys.items():
        if "/" in k or len(k) > KEY:
            sys.exit("a prefix the table can not hold: " + k)
        if k[:2] in NONE:
            continue
        flags = LIKELY if k in likely else 0
        if re.match(r"[AKNW][HLP]", k):
            flags = US | (flags if k == "KH8" else 0)
        if dxcc in MANY:
            cq = AREA.get(k, 0)
        val[k] = (dxcc, cq, CONT.index(cont) | flags)
    out = {}
    for k in sorted(val, key=len):
        p = longest(k[:-1], out) if len(k) > 1 else None
        if not p or out[p] != val[k]:
            out[k] = val[k]
    return ents, out


def main():
    a = argparse.ArgumentParser()
    a.add_argument("cty")
    a.add_argument("-o", default="src/app/dxcc_tab.c")
    a = a.parse_args()
    ents, tab = table(a.cty)
    vals = sorted(set(tab.values()))
    rows = sorted((pack(k), vals.index(v), k) for k, v in tab.items())
    ident = zlib.crc32(repr((rows, vals)).encode())
    cont = collections.defaultdict(set)
    for v in tab.values():
        cont[v[0]].add(v[2] & 15)
    w = []
    p = w.append
    p("/* Made by tools/mkdxcc.py from the Country Files' cty.csv: do not edit.")
    p(" * Call sign prefixes to DXCC entities (dxcc.h), without the file's whole")
    p(" * call signs. The file's licence:")
    p(" *")
    for s in LICENCE.strip().split("\n"):
        p((" * " + s).rstrip())
    p(" */")
    p('#include "dxcc.h"')
    p("")
    p("const uint32_t dxcc_tab_id = 0x%08Xu;" % ident)
    p("const uint16_t dxcc_n_keys = %d;" % len(rows))
    p("")
    p("/* the entity (ADIF's number), the CQ zone (0: more than one), the continent and the DXCC_* bits */")
    p("const struct dxcc_val dxcc_vals[%d] = {" % len(vals))
    for i in range(0, len(vals), 6):
        p("    " + " ".join("{ %d, %d, 0x%02X }," % v for v in vals[i:i + 6]))
    p("};")
    p("")
    p("/* the prefixes in order, %d letters and digits in base 37; and which of dxcc_vals each is */" % KEY)
    p("const uint32_t dxcc_keys[%d] = {" % len(rows))
    for i in range(0, len(rows), 8):
        p("    " + " ".join("%du," % r[0] for r in rows[i:i + 8]))
    p("};")
    p("const uint16_t dxcc_key_val[%d] = {" % len(rows))
    for i in range(0, len(rows), 20):
        p("    " + " ".join("%d," % r[1] for r in rows[i:i + 20]))
    p("};")
    with open(a.o, "w", newline="\n") as f:
        f.write("\n".join(w) + "\n")
    print("%d entities, %d prefixes, %d values: %d bytes" % (len(ents), len(rows), len(vals), len(rows) * 6 + len(vals) * 4))


LICENCE = """
Copyright (c) 1994- Jim Reisert, AD1C (www.country-files.com)

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
"""

if __name__ == "__main__":
    main()
