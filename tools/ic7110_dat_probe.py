#!/usr/bin/env python3
"""Describe the layout of an IC-7110 firmware .dat on your own laptop.

READ ONLY. This opens the file you point it at, reads it once, and prints a
report: the header, the sections it is built from, and whatever sits in the
bytes after them. It never writes the file, never changes a radio, and never
flashes anything. Its one purpose is to answer two questions about a copy you
already have:

  1. How is the container laid out (so a port knows how to read it)?
  2. Is the update signed (so we know whether custom firmware is even possible)?

It does not defeat, forge or remove a signature, and it cannot: it only
measures. If the file turns out to be properly signed, that is the answer, and
there is no custom-firmware path into the radio short of Icom opening one.

Keep the firmware file on your own machine. Do not send it, commit it, or
paste its payload anywhere. Paste back only this tool's report (the header and
trailer hex it prints are structure, not the firmware's code). The report is
enough to reason about the format together.

  python3 -I ic7110_dat_probe.py 7110E102.dat

Nothing but the standard library. W1BAW / ShackBox, MIT. Written from the
public structure notes in CLAUDE.md and Icom's published pages; the real file
was never seen when this was written, so treat every "looks like" as a guess
to check, not a fact.
"""

import argparse
import hashlib
import math
import sys
from collections import Counter

# What Bruce's first look recorded (CLAUDE.md), used only to cross-check, never
# required. If the real file disagrees, the tool reports what IS there.
EXPECT_MAGIC = bytes([0x44, 0x55, 0x55, 0x99])
MAGIC_705 = bytes([0x44, 0x00, 0x77, 0x55])
HDR_FIELDS_FROM = 0x40  # LE32 fields begin around here
DATA_FROM_GUESS = 0x79  # sections begin around here


def shannon(b):
    """Bits of entropy per byte (0..8). High (~7.9+) means random-looking:
    a signature, a key, or compressed/encrypted data. Low means structure."""
    if not b:
        return 0.0
    counts = Counter(b)
    n = len(b)
    return -sum((c / n) * math.log2(c / n) for c in counts.values())


def le32(b, off):
    if off + 4 > len(b):
        return None
    return int.from_bytes(b[off:off + 4], "little")


def hexdump(b, base=0, limit=0x80):
    """A plain hex+ASCII dump of up to `limit` bytes, for pasting back."""
    out = []
    for i in range(0, min(len(b), limit), 16):
        row = b[i:i + 16]
        hexs = " ".join(f"{x:02x}" for x in row)
        text = "".join(chr(x) if 32 <= x < 127 else "." for x in row)
        out.append(f"  {base + i:08x}  {hexs:<47}  {text}")
    if len(b) > limit:
        out.append(f"  ... {len(b) - limit} more bytes")
    return "\n".join(out)


def find_section_table(b, filesize):
    """Look for the run of lengths that describes the sections.

    Two shapes are tried, no sizes hard-coded:
      - five or more consecutive LE32 *sizes* whose sum, plus a small header
        and trailer, comes out at the file size;
      - the same as (offset, size) pairs with rising offsets inside the file.
    Returns (kind, table_offset, sections) or None. `sections` is a list of
    (offset, size); offsets for the size-only shape start at DATA_FROM_GUESS
    and are refined to whatever start makes the walk end at the file.
    """
    words = [(off, le32(b, off)) for off in range(0x10, min(len(b), 0x200), 4)]
    words = [(off, v) for off, v in words if v is not None]

    best = None
    # size-only runs
    for start in range(len(words)):
        for count in range(5, 9):
            run = words[start:start + count]
            if len(run) < count:
                break
            sizes = [v for _, v in run]
            if any(s == 0 or s > filesize for s in sizes):
                continue
            total = sum(sizes)
            gap = filesize - total
            # header + trailer should be small next to a 13 MB file
            if 0 <= gap <= 0x4000:
                cand = ("sizes", run[0][0], sizes, gap)
                if best is None or gap < best[3]:
                    best = cand
    if best:
        _, table_off, sizes, gap = best
        # the data start is file minus trailer minus payload; assume trailer
        # is the slack at the end, data starts right after the header
        data_start = filesize - gap  # wrong end; corrected below by walking
        # Walk from a plausible header end: try the documented guess, then
        # whatever start lands the last section flush with (filesize - trailer).
        for data_start in (DATA_FROM_GUESS, table_off + len(sizes) * 4, 0x80, 0x100):
            off = data_start
            secs = []
            ok = True
            for s in sizes:
                if off + s > filesize:
                    ok = False
                    break
                secs.append((off, s))
                off += s
            if ok and 0 <= filesize - off <= 0x4000:
                return ("sizes", table_off, secs, filesize - off)
        return ("sizes", table_off, [(None, s) for s in sizes], gap)

    # (offset, size) pairs
    for start in range(len(words)):
        for count in range(5, 9):
            run = words[start:start + 2 * count:1]
            if len(run) < 2 * count:
                break
            pairs = [(run[i][1], run[i + 1][1]) for i in range(0, 2 * count, 2)]
            if any(o >= filesize or s == 0 or o + s > filesize for o, s in pairs):
                continue
            offs = [o for o, _ in pairs]
            if offs == sorted(offs) and offs[0] < 0x1000:
                return ("pairs", run[0][0], pairs, None)
    return None


SEQ = 0x30  # ASN.1 SEQUENCE: starts DER signatures, certs and keys
INT = 0x02  # ASN.1 INTEGER: the r and s of an ECDSA signature


def scan_der(b, base):
    """Find ASN.1 SEQUENCE/INTEGER shapes: DER-wrapped ECDSA signatures look
    like SEQUENCE { INTEGER r, INTEGER s }, and certs/keys start SEQUENCE."""
    hits = []
    i = 0
    while i < len(b) - 4:
        if b[i] == SEQ and b[i + 1] in (0x81, 0x82) or (b[i] == SEQ and 0x40 <= b[i + 1] <= 0x7f):
            if b[i + 1] == 0x82:
                ln = int.from_bytes(b[i + 2:i + 4], "big")
                body = i + 4
            elif b[i + 1] == 0x81:
                ln = b[i + 2]
                body = i + 3
            else:
                ln = b[i + 1]
                body = i + 2
            kind = "SEQUENCE"
            if body < len(b) and b[body] == INT:
                kind = "SEQUENCE{INTEGER..}  (ECDSA-signature shape)"
            hits.append((base + i, ln, kind))
            i = body
        else:
            i += 1
    return hits


def find_sig_blocks(b, base):
    """Windows of ~96 bytes (P-384 r||s) or ~64 (P-256) that are high-entropy
    with no run of zeros: a raw signature rather than code or padding."""
    hits = []
    for size, name in ((96, "P-384 r||s"), (64, "P-256 r||s")):
        step = 16
        for i in range(0, len(b) - size, step):
            w = b[i:i + size]
            if shannon(w) >= 7.3 and b"\x00\x00\x00\x00" not in w and bytes(4) not in w:
                hits.append((base + i, size, name))
    # fold overlapping hits
    folded = []
    for h in hits:
        if folded and h[0] - folded[-1][0] < h[1]:
            continue
        folded.append(h)
    return folded


def report(path, max_trailer):
    with open(path, "rb") as f:
        b = f.read()
    n = len(b)
    print(f"file        {path}")
    print(f"size        {n} bytes (0x{n:x})")
    for algo in ("md5", "sha1", "sha256", "sha384"):
        print(f"{algo:<11} {hashlib.new(algo, b).hexdigest()}")
    print()

    magic = b[:4]
    tag = "IC-7110 (as recorded)" if magic == EXPECT_MAGIC else (
        "IC-705 container" if magic == MAGIC_705 else "unknown")
    print(f"magic       {magic.hex(' ')}   {tag}")
    print("header      first 0x80 bytes:")
    print(hexdump(b[:0x80]))
    print()
    print("header LE32 fields (0x40..0x80), decimal / hex:")
    for off in range(HDR_FIELDS_FROM, 0x80, 4):
        v = le32(b, off)
        note = ""
        if v is not None:
            if v < n:
                note = "  <- fits as an offset or size"
        print(f"  @0x{off:02x}  {v}  (0x{v:x}){note}")
    print()

    table = find_section_table(b, n)
    if not table:
        print("sections    could not find a size/offset table automatically.")
        print("            Paste the header dump above and we work it out together.")
        secs, trailer_at = [], None
    else:
        kind, toff, secs, slack = table
        print(f"sections    found a {kind} table at 0x{toff:x}, {len(secs)} sections:")
        for i, (off, size) in enumerate(secs):
            if off is None:
                print(f"  [{i}] size {size} (0x{size:x})  (offset not resolved)")
                continue
            chunk = b[off:off + size]
            print(f"  [{i}] @0x{off:<8x} size {size} (0x{size:x})  "
                  f"entropy {shannon(chunk[:1 << 16]):.2f}  "
                  f"sha256 {hashlib.sha256(chunk).hexdigest()[:16]}..")
        resolved = [s for s in secs if s[0] is not None]
        trailer_at = max((o + s for o, s in resolved), default=None)
    print()

    if trailer_at is not None and trailer_at < n:
        trailer = b[trailer_at:]
        print(f"trailer     {len(trailer)} bytes (0x{len(trailer):x}) after the last section, "
              f"at 0x{trailer_at:x}")
        print(f"            entropy {shannon(trailer):.2f}  "
              f"(a signature region is high, ~7.9; metadata/padding is lower)")
        print(hexdump(trailer, base=trailer_at, limit=max_trailer))
        print()
        der = scan_der(trailer, trailer_at)
        raw = find_sig_blocks(trailer, trailer_at)
        if der:
            print("            ASN.1/DER shapes in the trailer:")
            for at, ln, k in der[:20]:
                print(f"              @0x{at:x} len {ln}  {k}")
        if raw:
            print("            raw high-entropy signature-sized blocks:")
            for at, size, name in raw[:20]:
                print(f"              @0x{at:x} {size} bytes  ({name})")
        print()
        signed_guess = bool(der) or bool(raw) or shannon(trailer) >= 7.5
        print("verdict     " + (
            "LOOKS SIGNED: the trailer carries signature-shaped data. If the\n"
            "            bootloader checks it, custom firmware cannot be loaded. This\n"
            "            needs confirming against Icom's public key, not guessed from shape."
            if signed_guess else
            "No signature shape stood out. That is NOT proof it is unsigned: the\n"
            "            signature could be elsewhere, or over the whole file. Next we'd\n"
            "            compare section hashes with any values stored in the header."))
    else:
        print("trailer     not located (no resolved sections).")

    print()
    print("Note for context: a researcher reported the Japanese 1.02 package signed")
    print("ECDSA P-384/SHA-384 and did not check the European one. This tool measures;")
    print("it does not verify, defeat or forge any signature.")


def main(argv):
    ap = argparse.ArgumentParser(description="Read-only layout probe for an IC-7110 .dat.")
    ap.add_argument("file", help="the firmware .dat on this computer (never modified)")
    ap.add_argument("--max-trailer", type=lambda x: int(x, 0), default=0x800,
                    help="bytes of the trailer to dump (default 0x800)")
    args = ap.parse_args(argv)
    try:
        report(args.file, args.max_trailer)
    except FileNotFoundError:
        print(f"not found: {args.file}", file=sys.stderr)
        return 1
    except OSError as e:
        print(f"could not read {args.file}: {e}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
