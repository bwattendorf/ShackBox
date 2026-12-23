#!/usr/bin/env python3
"""tools/region_code_line.py: an owner's pasted `region` lines become one
radio_region_codes[] entry; anything missing, doubled, malformed, a plan
that does not fit the radio's letter, or a code already in the table is
refused; the EEPROM tag line never reaches the output. The codes here are
made up (12 34 56), except the development radio's, read from the table."""
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import region_code_line as rc  # noqa: E402

checks = failed = 0


def check(name, ok, got=""):
    global checks, failed
    checks += 1
    if not ok:
        failed += 1
        print("FAIL %s %s" % (name, got))


def refused(name, fn):
    try:
        fn()
    except ValueError:
        check(name, True)
        return
    check(name, False, "not refused")


GOOD = """region: E (sub-CPU E, tag E)
  sub-CPU: E, version "E", code 12 34 56
  EEPROM tag: E, "-E99"
  EEPROM code: 12 34 56 00
  transmit: band plan narrowest (the code's: narrowest), J lock no, region hold no
"""
TABLE = open(rc.TABLE, encoding="utf-8").read()

# a good report: one line, the plan's name, both codes, nothing of the tag
out = rc.make(GOOD, "uk", "UK (owner report, test)", TABLE)
check("good: one line", out.count("\n") == 0 and out.strip().startswith("{"), out)
check("good: sub-CPU code", "{ 0x12, 0x34, 0x56 }" in out, out)
check("good: EEPROM code", "{ 0x12, 0x34, 0x56, 0x00 }" in out, out)
check("good: plan", "TXG_REGION_UK" in out, out)
check("good: the tag never in it", "-E99" not in out and "tag" not in out.lower(), out)
# its line parses back as the table's own entries do
check("good: reads back as a table entry", ((0x12, 0x34, 0x56), (0x12, 0x34, 0x56, 0x00)) in rc.known_codes(out), out)
for p in ("us", "eu"):
    check("plan " + p, rc.PLANS[p] in rc.make(GOOD, p, "x", TABLE))

# the table's own entry is found, and a report of it is refused
known = rc.known_codes(TABLE)
check("the table has the development radio", len(known) >= 1, str(known))
m = re.search(r"\{\s*\{\s*(0x[^{}]*)\}\s*,\s*\{\s*(0x[^{}]*)\}", TABLE[TABLE.index("radio_region_codes[] = {"):])
sub = " ".join("%02x" % int(x, 16) for x in m.group(1).split(","))
ee = " ".join("%02x" % int(x, 16) for x in m.group(2).split(","))
dup = GOOD.replace("code 12 34 56", "code " + sub).replace("EEPROM code: 12 34 56 00", "EEPROM code: " + ee)
refused("a code already in the table", lambda: rc.make(dup, "us", "x", TABLE))

# missing, doubled or malformed lines
refused("no sub-CPU line", lambda: rc.make(GOOD.replace("sub-CPU: E", "sub-CPU: no report in 5 s"), "uk", "x", TABLE))
refused("no EEPROM code", lambda: rc.make(GOOD.replace("EEPROM code: 12 34 56 00", "EEPROM code: not read"), "uk", "x", TABLE))
refused("two reports pasted", lambda: rc.make(GOOD + GOOD, "uk", "x", TABLE))
refused("a short EEPROM code", lambda: rc.make(GOOD.replace("12 34 56 00", "12 34 56"), "uk", "x", TABLE))
refused("not hex", lambda: rc.make(GOOD.replace("code 12 34 56", "code 12 3g 56"), "uk", "x", TABLE))
refused("empty text", lambda: rc.make("", "uk", "x", TABLE))

# plans against the radio's letter
refused("an E radio as jp", lambda: rc.make(GOOD, "jp", "x", TABLE))
jrad = GOOD.replace("sub-CPU: E,", "sub-CPU: J,")
refused("a J radio as uk", lambda: rc.make(jrad, "uk", "x", TABLE))
check("a J radio as jp", "TXG_REGION_JP" in rc.make(jrad, "jp", "x", TABLE))
refused("an unknown plan", lambda: rc.make(GOOD, "narrow", "x", TABLE))

# the note: it goes into a C string
refused("a quote in the note", lambda: rc.make(GOOD, "uk", 'a"b', TABLE))
refused("a backslash in the note", lambda: rc.make(GOOD, "uk", "a\\b", TABLE))
refused("an empty note", lambda: rc.make(GOOD, "uk", "", TABLE))
refused("a long note", lambda: rc.make(GOOD, "uk", "x" * 49, TABLE))

# the command line: exit 0 with the line, 1 with a reason
with tempfile.NamedTemporaryFile("w", suffix=".txt", delete=False, encoding="utf-8") as f:
    f.write(GOOD)
    path = f.name
try:
    r = subprocess.run([sys.executable, os.path.join(HERE, "region_code_line.py"), path, "--plan", "eu", "--what", "EU (test)"],
                       capture_output=True, text=True)
    check("cli: exit 0", r.returncode == 0, r.stderr)
    check("cli: the line", "TXG_REGION_EU" in r.stdout and "-E99" not in r.stdout, r.stdout)
    r = subprocess.run([sys.executable, os.path.join(HERE, "region_code_line.py"), path, "--plan", "jp", "--what", "x"],
                       capture_output=True, text=True)
    check("cli: refused exits 1", r.returncode == 1 and "refused" in r.stderr, r.stderr)
finally:
    os.unlink(path)

print("test_region_code_line: %d checks, %d failed" % (checks, failed))
sys.exit(1 if failed else 0)
