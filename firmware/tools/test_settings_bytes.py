#!/usr/bin/env python3
"""The settings byte map, as a test: src/rtos/settings.h and
docs/SETTINGS_MAP.md must agree, and no field may overlap another.

    python3 tools/test_settings_bytes.py [SETTINGS_H] [SETTINGS_MAP]

Builds and runs nothing. It reads `struct settings` out of settings.h and
lays it out the way the C compiler does (natural alignment: 1 for
uint8_t/int8_t/char, 2 for uint16_t, 4 for uint32_t; the struct padded to
its widest member, 4), which gives every field's byte offset and the
struct's size. Several in-flight branches each append a field at the first
free byte, so a careless merge can put two different fields at the same
byte or leave settings.h and the map saying different sizes. This catches
that:

  - every field's documented byte (a >=3-digit number at the head of its
    own `/* ... */`, as `640`, `byte 412`, `729..759` or `464:`; 1-2 digit
    leading tokens are values, not bytes, and are skipped) must equal the
    offset the layout puts it at, so two fields cannot claim one byte
    without one of them disagreeing with where it really is;

  - the layout's field offsets must strictly increase (no field starts at
    or before the one before it);

  - docs/SETTINGS_MAP.md's "<N> bytes of data" must equal the computed
    size, and its table's byte ranges must start at 0, not overlap, run on
    without a gap, end at size - 1, and each range's first byte must be a
    real field's offset.

It also feeds itself a few bad inputs (a field documented at the wrong
byte, a map with two ranges over one byte, a map whose size is wrong) and
checks that each is caught, so the checker itself is exercised.

Prints "test_settings_bytes: N checks, M failed" as the C tests do
(src/Makefile).
"""
import re
import sys
from pathlib import Path

checks = failed = 0


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("test_settings_bytes: FAIL: " + what)


# --- the C natural-alignment layout of struct settings -------------------

SIZE = {"uint8_t": 1, "int8_t": 1, "char": 1,
        "uint16_t": 2, "int16_t": 2, "uint32_t": 4, "int32_t": 4}


def struct_body(text):
    """The text between `struct settings {` and its matching `}`."""
    m = re.search(r"struct\s+settings\s*\{", text)
    if not m:
        raise ValueError("no `struct settings {` found")
    i = m.end()
    depth, j = 1, i
    while depth and j < len(text):
        if text[j] == "{":
            depth += 1
        elif text[j] == "}":
            depth -= 1
        j += 1
    if depth:
        raise ValueError("struct settings { not closed")
    return text[i:j - 1]


def layout(text):
    """[(name, offset, nbytes), ...], total size. Raises on an unknown type."""
    body = re.sub(r"/\*.*?\*/", " ", struct_body(text), flags=re.S)
    off = 0
    maxalign = 1
    fields = []
    for decl in body.split(";"):
        decl = decl.strip()
        if not decl:
            continue
        typ, _, rest = decl.partition(" ")
        if typ not in SIZE:
            raise ValueError("unknown type in %r" % decl)
        base = SIZE[typ]
        for name in rest.split(","):
            name = name.strip()
            n = base
            for d in re.findall(r"\[(\d+)\]", name):
                n *= int(d)
            ident = name.split("[")[0].strip()
            off += (-off) % base            # align to this type
            fields.append((ident, off, n))
            off += n
            maxalign = max(maxalign, base)
    return fields, off + ((-off) % maxalign)


# --- the byte each field documents for itself ---------------------------

# a comment whose first token is a >=3-digit byte number (value tokens are
# 1-2 digits: "1: af...", "0 none") optionally written "byte NNN", and
# optionally a range "NNN..MMM" or followed by a colon. This loose form is
# only used for a TRAILING comment on the field's own line ("640 RTTY...",
# "byte 412", "byte 421: ...", "464: ..."), where the number always is the
# field's own byte.
HEAD_BYTE = re.compile(r"\s*(?:byte\s+)?(\d{3,4})(?:\.\.\d+)?\s*[:.\s]")
# A LEADING comment is prose, so only its strict "NNN:" or "NNN..MMM:" head
# (the number or range then a colon at once) is a byte annotation for the
# field that follows ("613:", "760:", "764..775:"). "byte 131 was the
# padding ...", "bytes 126..127 are padding", "bytes 616..634 ..." are
# history or spans, not this field's byte, and are skipped.
LEAD_BYTE = re.compile(r"\s*(\d{3,4})(?:\.\.\d+)?:")


def head_byte(comment):
    m = HEAD_BYTE.match(comment)
    return int(m.group(1)) if m else None


def lead_byte(comment):
    m = LEAD_BYTE.match(comment)
    return int(m.group(1)) if m else None


def documented_bytes(text):
    """{field_name: byte} for every field whose own comment heads with a
    byte number, taking the trailing comment on the field's own line first,
    else the comment block just before it."""
    body = struct_body(text)
    out = {}
    pos = 0
    pending_lead = None          # last leading comment's head byte
    n = len(body)
    while pos < n:
        c = body[pos]
        if c.isspace():
            pos += 1
            continue
        if c == "/" and body[pos + 1:pos + 2] == "*":
            end = body.find("*/", pos + 2)
            if end < 0:
                break
            text_c = body[pos + 2:end]
            pending_lead = lead_byte(text_c)
            pos = end + 2
            continue
        # a declaration runs up to the next ';'
        semi = body.find(";", pos)
        if semi < 0:
            break
        seg = body[pos:semi]
        # strip any comments inside the declaration segment
        decl = re.sub(r"/\*.*?\*/", " ", seg, flags=re.S).strip()
        m = re.match(r"(uint\d+_t|int\d+_t|char)\s+(.*)", decl, re.S)
        if m:
            first = m.group(2).split(",")[0].split("[")[0].strip()
            # a trailing comment on the same line, right after the ';'
            rest = body[semi + 1:]
            tm = re.match(r"\s*/\*(.*?)\*/", rest, re.S)
            trail = None
            if tm and "\n" not in rest[:tm.start(1)]:
                trail = head_byte(tm.group(1))
            byte = trail if trail is not None else pending_lead
            if first and byte is not None:
                out.setdefault(first, byte)
        pending_lead = None
        pos = semi + 1
    return out


# --- docs/SETTINGS_MAP.md ------------------------------------------------

def map_declared_size(md):
    m = re.search(r"version 3\*\*,\s*(\d+)\s+bytes of data", md)
    if not m:
        m = re.search(r"(\d+)\s+bytes of data", md)
    return int(m.group(1)) if m else None


def map_ranges(md):
    out = []
    for line in md.splitlines():
        m = re.match(r"\|\s*(\d+)\.\.(\d+)\s*\|", line)
        if m:
            out.append((int(m.group(1)), int(m.group(2))))
    return out


def check_map(report, size, offsets, ranges, declared, label):
    """Run the map checks against a given size/offsets, sending each result
    to `report(cond, what)`. `label` tags messages so the self-tests, which
    pass their own counting `report`, read clearly."""
    report(declared == size,
           "%s: map says %r bytes of data, layout is %d"
           % (label, declared, size))
    report(bool(ranges), "%s: the map has a byte table" % label)
    prev_hi = -1
    for lo, hi in ranges:
        report(lo == prev_hi + 1,
               "%s: range %d..%d follows a gap/overlap (prev ended %d)"
               % (label, lo, hi, prev_hi))
        report(hi >= lo, "%s: range %d..%d runs backward" % (label, lo, hi))
        report(lo in offsets,
               "%s: range start %d is not a field offset" % (label, lo))
        prev_hi = hi
    if ranges:
        report(ranges[0][0] == 0, "%s: the table starts at byte 0" % label)
        report(prev_hi == size - 1,
               "%s: the table ends at %d, size - 1 is %d"
               % (label, prev_hi, size - 1))


def main():
    here = Path(__file__).resolve().parent.parent
    sh = Path(sys.argv[1]) if len(sys.argv) > 1 else here / "src/rtos/settings.h"
    mp = Path(sys.argv[2]) if len(sys.argv) > 2 else here / "docs/SETTINGS_MAP.md"

    text = sh.read_text()
    fields, size = layout(text)
    offsets = dict((n, o) for n, o, _ in fields)
    offset_set = set(offsets.values())

    # the struct is a sensible size
    ok(size > 0 and size % 4 == 0,
       "the struct size (%d) is a positive multiple of 4" % size)

    # offsets strictly increase: no field starts on or before the one before
    last = -1
    mono = True
    for n, o, _ in fields:
        if o <= last:
            mono = False
        last = o
    ok(mono, "every field starts after the one before it (no overlap)")
    ok(len(fields) > 100, "settings.h parsed (%d fields)" % len(fields))

    # every documented byte matches where the field really is
    doc = documented_bytes(text)
    ok(len(doc) > 40, "fields carry byte annotations (%d)" % len(doc))
    for name, byte in sorted(doc.items(), key=lambda kv: kv[1]):
        if name in offsets:
            ok(offsets[name] == byte,
               "%s is documented at byte %d but lies at %d"
               % (name, byte, offsets[name]))
        else:
            ok(False, "documented field %r is not in the layout" % name)

    # the map agrees
    md = mp.read_text()
    check_map(ok, size, offset_set, map_ranges(md), map_declared_size(md), "map")

    # --- the checker catches bad input (self-tests) ----------------------
    # a counting reporter that does not touch the real tally
    def counting():
        box = [0]

        def report(cond, _what):
            if not cond:
                box[0] += 1
        return report, box

    # a field documented at the wrong byte is read as that wrong byte
    wrong = text.replace("uint8_t pskrep;",
                         "uint8_t pskrep; /* 999 wrong */", 1)
    d2 = documented_bytes(wrong)
    ok(d2.get("pskrep") == 999 and offsets.get("pskrep") != 999,
       "self-test: a wrong byte annotation is read (999 != real offset)")

    # two ranges that cover the same bytes (a careless two-branch merge)
    # are caught
    rep, box = counting()
    check_map(rep, size, offset_set, [(0, 500), (400, size - 1)], size,
              "selftest-overlap")
    ok(box[0] > 0, "self-test: an overlapping map range is caught")

    # a map whose declared size is wrong is caught
    rep, box = counting()
    check_map(rep, size, offset_set, map_ranges(md), size + 8, "selftest-size")
    ok(box[0] > 0, "self-test: a wrong map size is caught")

    print("test_settings_bytes: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
