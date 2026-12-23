#!/usr/bin/env python3
"""One entry of firmware/src/app/radio_region.c's radio_region_codes[] from
an owner's console "region" output (issue #102).

An owner of a European or UK IC-705 runs `region` over USB and sends its
"sub-CPU" and "EEPROM code" lines (the issue form "Region code" asks for
those only). This reads the pasted text, checks both codes are there and
well formed, and prints the C line to add, with the plan the owner's stock
radio uses (us, uk, eu, jp), e.g.

    python3 tools/region_code_line.py --plan uk --what "UK (owner report, #120)" pasted.txt

Nothing else from the text is used or printed: the EEPROM tag line, if
pasted, is ignored. Exit 0 with the line, 1 with the reason when refused.
A code already in the table is refused (one entry per code)."""
import argparse
import os
import re
import sys

PLANS = {"us": "TXG_REGION_US", "uk": "TXG_REGION_UK", "eu": "TXG_REGION_EU", "jp": "TXG_REGION_JP"}
HERE = os.path.dirname(os.path.abspath(__file__))
TABLE = os.path.join(HERE, "..", "src", "app", "radio_region.c")

SUB_RE = re.compile(r"sub-CPU:\s*([EJ]),.*?code\s+([0-9a-fA-F]{2})\s+([0-9a-fA-F]{2})\s+([0-9a-fA-F]{2})\b")
EE_RE = re.compile(r"EEPROM code:\s*([0-9a-fA-F]{2})\s+([0-9a-fA-F]{2})\s+([0-9a-fA-F]{2})\s+([0-9a-fA-F]{2})\b")


def parse(text):
    """(letter, sub[3], ee[4]) or raise ValueError with the reason"""
    subs = SUB_RE.findall(text)
    ees = EE_RE.findall(text)
    if len(subs) != 1:
        raise ValueError("need exactly one \"sub-CPU: E|J, ... code xx xx xx\" line (found %d)" % len(subs))
    if len(ees) != 1:
        raise ValueError("need exactly one \"EEPROM code: xx xx xx xx\" line (found %d)" % len(ees))
    letter = subs[0][0]
    sub = [int(x, 16) for x in subs[0][1:]]
    ee = [int(x, 16) for x in ees[0]]
    return letter, sub, ee


def known_codes(table_text):
    """the (sub, ee) pairs already in radio_region_codes[]"""
    out = set()
    for m in re.finditer(r"\{\s*\{\s*(0x[^{}]*)\}\s*,\s*\{\s*(0x[^{}]*)\}\s*,\s*TXG_REGION_", table_text):
        sub = tuple(int(x, 16) for x in m.group(1).split(","))
        ee = tuple(int(x, 16) for x in m.group(2).split(","))
        out.add((sub, ee))
    return out


def line(sub, ee, plan, what):
    if plan not in PLANS:
        raise ValueError("plan must be one of " + ", ".join(sorted(PLANS)))
    if not what or '"' in what or "\\" in what or len(what) > 48:
        raise ValueError("--what: a short note, no quotes or backslashes, 48 characters at most")
    hx = lambda v: ", ".join("0x%02x" % b for b in v)
    return '    { { %s }, { %s }, %s, "%s" },' % (hx(sub), hx(ee), PLANS[plan], what)


def make(text, plan, what, table_text):
    letter, sub, ee = parse(text)
    if letter == "J" and plan != "jp":
        raise ValueError("a J radio is Japan's whatever its code: plan jp only")
    if letter == "E" and plan == "jp":
        raise ValueError("an E radio cannot take the Japan plan")
    if (tuple(sub), tuple(ee)) in known_codes(table_text):
        raise ValueError("this code is in the table already")
    return line(sub, ee, plan, what)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("file", help="the pasted region output (- for stdin)")
    ap.add_argument("--plan", required=True, choices=sorted(PLANS))
    ap.add_argument("--what", required=True, help="the note for the log, e.g. \"UK (owner report, #120)\"")
    a = ap.parse_args()
    text = sys.stdin.read() if a.file == "-" else open(a.file, encoding="utf-8", errors="replace").read()
    try:
        with open(TABLE, encoding="utf-8") as f:
            table = f.read()
        print(make(text, a.plan, a.what, table))
    except ValueError as e:
        print("refused: %s" % e, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
